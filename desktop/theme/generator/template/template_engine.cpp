#include "theme/generator/template/template_engine.h"

#include "config/atomic_file.h"
#include "config/toml.h" // IWYU pragma: keep
#include "core/log.h"
#include "system/process/process.h"
#include "theme/generator/color.h"
#include "theme/generator/hook_runner.h"
#include "theme/generator/material/dynamic_scheme.h"
#include "theme/generator/template/template_filters.h"
#include "theme/palette.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <ranges>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace pollen::desktop::theme {

  namespace {

    constexpr Logger kLog("template_engine");

    struct ScopeValue;
    using ScopeArray = std::vector<ScopeValue>;
    using ScopeMap = std::unordered_map<std::string, ScopeValue>;

    struct ScopeValue {
      using Storage = std::variant<std::monostate, bool, double, std::string, filters::RichColor, ScopeArray, ScopeMap>;
      Storage value;

      ScopeValue() = default;
      ScopeValue(bool v) : value(v) {}
      ScopeValue(double v) : value(v) {}
      ScopeValue(int v) : value(static_cast<double>(v)) {}
      ScopeValue(std::string v) : value(std::move(v)) {}
      ScopeValue(const char* v) : value(std::string(v)) {}
      ScopeValue(filters::RichColor v) : value(v) {}
      ScopeValue(ScopeArray v) : value(std::move(v)) {}
      ScopeValue(ScopeMap v) : value(std::move(v)) {}
    };

    struct TextNode {
      std::string text;
      size_t line = 1;
    };

    struct ForNode;
    struct IfNode;
    using Node = std::variant<TextNode, ForNode, IfNode>;

    struct ForNode {
      std::vector<std::string> variables;
      std::string iterable;
      std::vector<Node> body;
    };

    struct IfNode {
      size_t line = 1;
      std::string conditionExpr;
      bool negated = false;
      std::vector<Node> thenBody;
      std::vector<Node> elseBody;
    };

    class VariableScope {
    public:
      void push(ScopeMap bindings = {}) { m_scopes.push_back(std::move(bindings)); }
      void pop() {
        if (!m_scopes.empty()) {
          m_scopes.pop_back();
        }
      }
      void set(std::string name, ScopeValue value) {
        if (m_scopes.empty()) {
          m_scopes.emplace_back();
        }
        m_scopes.back()[std::move(name)] = std::move(value);
      }
      const ScopeValue* get(const std::string& name) const {
        for (const auto& scope : std::views::reverse(m_scopes)) {
          if (auto found = scope.find(name); found != scope.end()) {
            return &found->second;
          }
        }
        return nullptr;
      }
      bool active() const { return !m_scopes.empty(); }

    private:
      std::vector<ScopeMap> m_scopes;
    };

    ScopeValue tomlToScopeValue(const toml::node& node) {
      if (const auto* tbl = node.as_table()) {
        ScopeMap map;
        for (const auto& [k, v] : *tbl) {
          map[std::string(k.str())] = tomlToScopeValue(v);
        }
        return ScopeValue(std::move(map));
      }
      if (const auto* arr = node.as_array()) {
        ScopeArray out;
        for (const auto& v : *arr) {
          out.push_back(tomlToScopeValue(v));
        }
        return ScopeValue(std::move(out));
      }
      if (const auto* str = node.as_string()) {
        return ScopeValue(str->get());
      }
      if (const auto* i = node.as_integer()) {
        return ScopeValue(static_cast<double>(i->get()));
      }
      if (const auto* f = node.as_floating_point()) {
        return ScopeValue(f->get());
      }
      if (const auto* b = node.as_boolean()) {
        return ScopeValue(b->get());
      }
      return ScopeValue();
    }

    constexpr std::string_view kUnknownPrefix = "{{";

    const std::unordered_set<std::string> kKnownFormats = {
        "hex", "hex_stripped", "rgb",  "rgb_csv", "rgba", "hsl",        "hsla",
        "red", "green",        "blue", "alpha",   "hue",  "saturation", "lightness",
    };

    const std::unordered_map<std::string, int> kSupportedFilters = {
        {"grayscale", 0},      {"invert", 0},   {"set_alpha", 1},  {"set_lightness", 1},  {"set_hue", 1},
        {"set_saturation", 1}, {"set_red", 1},  {"set_green", 1},  {"set_blue", 1},       {"lighten", 1},
        {"darken", 1},         {"saturate", 1}, {"desaturate", 1}, {"auto_lightness", 1}, {"rotate_hue", 1},
    };

    const std::unordered_set<std::string> kColorArgFilters = {"blend", "harmonize"};

    constexpr std::array<int, 18> kPaletteTones = {0,  5,  10, 15, 20, 25, 30, 35, 40,
                                                   50, 60, 70, 80, 90, 95, 98, 99, 100};
    const std::regex kBlockRegex(R"(<\*([\s\S]*?)\*>)");
    const std::regex kExprRegex(R"(\{\{([^}\n]+?)\}\})");

    std::string scopeValueToString(const ScopeValue& value);

    bool isTruthy(const ScopeValue& value) {
      if (std::holds_alternative<std::monostate>(value.value)) {
        return false;
      }
      if (const auto* b = std::get_if<bool>(&value.value)) {
        return *b;
      }
      if (const auto* n = std::get_if<double>(&value.value)) {
        return *n != 0.0;
      }
      if (const auto* s = std::get_if<std::string>(&value.value)) {
        const std::string lowered = StringUtils::toLower(StringUtils::trim(*s));
        return !(lowered.empty() || lowered == "false" || lowered == "0" || lowered == "none");
      }
      if (const auto* arr = std::get_if<ScopeArray>(&value.value)) {
        return !arr->empty();
      }
      if (const auto* map = std::get_if<ScopeMap>(&value.value)) {
        return !map->empty();
      }
      return true;
    }

    std::string scopeValueToString(const ScopeValue& value) {
      if (const auto* s = std::get_if<std::string>(&value.value)) {
        return *s;
      }
      if (const auto* b = std::get_if<bool>(&value.value)) {
        return *b ? "true" : "false";
      }
      if (const auto* n = std::get_if<double>(&value.value)) {
        const double rounded = std::round(*n);
        if (std::fabs(*n - rounded) < 1.0e-9) {
          std::ostringstream oss;
          oss << static_cast<long long>(rounded);
          return oss.str();
        }
        return StringUtils::formatDotDecimal(*n);
      }
      if (const auto* color = std::get_if<filters::RichColor>(&value.value)) {
        return color->color.toHex();
      }
      return "";
    }

    filters::RichColor asRichColor(const ScopeValue& value) {
      if (const auto* c = std::get_if<filters::RichColor>(&value.value)) {
        return *c;
      }
      if (const auto* s = std::get_if<std::string>(&value.value)) {
        return {Color::fromHex(*s), 1.0};
      }
      throw std::invalid_argument("value is not a color");
    }

    class EngineImpl {
    public:
      explicit EngineImpl(TemplateEngine::ThemeData themeData, TemplateEngine::Options options)
          : m_themeData(std::move(themeData)), m_options(std::move(options)) {}

      RenderResult render(std::string_view templateText) {
        m_errorCount = 0;
        const auto tokens = tokenize(templateText);
        size_t pos = 0;
        const auto nodes = parseNodes(tokens, pos, {});
        VariableScope scope;
        ScopeMap rootVars;
        if (m_options.configTable) {
          rootVars["config"] = tomlToScopeValue(*m_options.configTable);
        }
        rootVars["icon_theme"] = ScopeValue(m_options.iconTheme);
        if (m_options.appearance) {
          for (const auto& [key, value] : *m_options.appearance) {
            rootVars.emplace(key.str(), tomlToScopeValue(value));
          }
        }
        scope.push(std::move(rootVars));

        return {evaluateNodes(nodes, scope), m_errorCount};
      }

      RenderFileResult renderFile(const std::filesystem::path& inputPath, const std::filesystem::path& outputPath) {
        RenderFileResult result;
        std::ifstream in(inputPath);
        if (!in) {
          if (m_options.verbose) {
            kLog.warn("failed to open template input {}", inputPath.string());
          }
          return result;
        }
        std::stringstream buffer;
        buffer << in.rdbuf();
        if (m_options.verbose) {
          m_errors.emplace();
        }
        auto rendered = render(buffer.str());
        result.errorCount = rendered.errorCount;
        if (rendered.errorCount > 0) {
          if (m_errors) {
            kLog.warn(
                "failed to render template {} -> {}: {} distinct template error{}; output not written{}",
                inputPath.string(), outputPath.string(), m_errors->size(), m_errors->size() == 1 ? "" : "s",
                describeErrors()
            );
          }
          return result;
        }
        std::error_code ec;
        std::string previous;
        {
          std::ifstream existing(outputPath);
          if (existing) {
            std::stringstream prev;
            prev << existing.rdbuf();
            previous = prev.str();
          }
        }
        if (previous == rendered.text) {
          result.success = true;
          return result;
        }
        // Atomic replacement creates a new inode; preserve the existing file's permissions.
        std::optional<std::filesystem::perms> mode;
        if (const auto status = std::filesystem::status(outputPath, ec); !ec && std::filesystem::exists(status)) {
          mode = status.permissions();
        }
        if (!writeTextFileAtomic(outputPath, rendered.text, mode, AtomicWriteFallback::ExistingFile)) {
          if (m_options.verbose) {
            kLog.warn("failed to write template output {}", outputPath.string());
          }
          return result;
        }
        result.success = true;
        result.wrote = true;
        return result;
      }

    private:
      struct Token {
        bool isBlock = false;
        std::string text;
        size_t line = 1;
      };

      struct TemplateError {
        std::string message;
        std::vector<size_t> lines;
      };

      TemplateEngine::ThemeData m_themeData;
      TemplateEngine::Options m_options;
      int m_errorCount = 0;
      std::optional<std::vector<TemplateError>> m_errors;
      size_t m_line = 1;
      std::optional<ScopeMap> m_colorsMap;

      // Groups repeats of one mistake, so a removed color reads as one error with its lines.
      template <typename... Args> void logError(std::format_string<Args...> fmt, Args&&... args) {
        ++m_errorCount;
        if (!m_errors) {
          return;
        }
        auto message = std::format(fmt, std::forward<Args>(args)...);
        auto it = std::ranges::find(*m_errors, message, &TemplateError::message);
        if (it == m_errors->end()) {
          it = m_errors->insert(it, {std::move(message), {}});
        }
        if (!std::ranges::contains(it->lines, m_line)) {
          it->lines.push_back(m_line);
        }
      }

      void logFilterError(const std::string& filter, const std::string& base) {
        logError("cannot apply filter '{}' to '{}'", filter, base);
      }

      std::string describeErrors() const {
        std::string out;
        for (const auto& error : *m_errors) {
          out += std::format("\n  {} on line{} ", error.message, error.lines.size() == 1 ? "" : "s");
          for (size_t i = 0; i < error.lines.size(); ++i) {
            out += std::format("{}{}", i == 0 ? "" : ", ", error.lines[i]);
          }
        }
        return out;
      }

      static size_t countLines(std::string_view text) { return static_cast<size_t>(std::ranges::count(text, '\n')); }

      std::vector<Token> tokenize(std::string_view text) const {
        std::vector<Token> tokens;
        std::string input(text);
        size_t lastEnd = 0;
        size_t line = 1;
        for (auto it = std::sregex_iterator(input.begin(), input.end(), kBlockRegex); it != std::sregex_iterator();
             ++it) {
          auto start = static_cast<size_t>(it->position());
          size_t end = start + static_cast<size_t>(it->length());
          size_t lineStart = input.rfind('\n', start);
          lineStart = (lineStart == std::string::npos) ? 0 : (lineStart + 1);
          size_t adjustedStart = start;
          size_t adjustedEnd = end;
          if (StringUtils::trim(std::string_view(input).substr(lineStart, start - lineStart)).empty()) {
            size_t afterEnd = end;
            while (afterEnd < input.size() && (input[afterEnd] == ' ' || input[afterEnd] == '\t')) {
              ++afterEnd;
            }
            if (afterEnd == input.size() || input[afterEnd] == '\n') {
              adjustedStart = lineStart;
              adjustedEnd = afterEnd == input.size() ? afterEnd : afterEnd + 1;
            }
          }
          if (adjustedStart > lastEnd) {
            tokens.push_back({false, input.substr(lastEnd, adjustedStart - lastEnd), line});
            line += countLines(tokens.back().text);
          }
          tokens.push_back({true, StringUtils::trim((*it)[1].str()), line});
          line += countLines(std::string_view(input).substr(adjustedStart, adjustedEnd - adjustedStart));
          lastEnd = adjustedEnd;
        }
        if (lastEnd < input.size()) {
          tokens.push_back({false, input.substr(lastEnd), line});
        }
        return tokens;
      }

      std::vector<Node>
      parseNodes(const std::vector<Token>& tokens, size_t& pos, const std::unordered_set<std::string>& stopKeywords) {
        std::vector<Node> nodes;
        while (pos < tokens.size()) {
          const auto& token = tokens[pos];
          if (!token.isBlock) {
            nodes.emplace_back(TextNode{token.text, token.line});
            ++pos;
            continue;
          }
          const auto& cmd = token.text;
          bool shouldStop = false;
          for (const auto& kw : stopKeywords) {
            if (cmd.starts_with(kw)) {
              shouldStop = true;
              break;
            }
          }
          if (shouldStop) {
            return nodes;
          }
          if (cmd.starts_with("for ")) {
            nodes.emplace_back(parseFor(tokens, pos));
          } else if (cmd.starts_with("if ")) {
            nodes.emplace_back(parseIf(tokens, pos));
          } else {
            ++pos;
          }
        }
        return nodes;
      }

      ForNode parseFor(const std::vector<Token>& tokens, size_t& pos) {
        const auto& cmd = tokens[pos].text;
        m_line = tokens[pos].line;
        ++pos;
        std::smatch match;
        if (!std::regex_match(cmd, match, std::regex(R"(^for\s+(.+?)\s+in\s+(.+)$)"))) {
          logError("invalid loop '{}', expected 'for <name> in <list>'", cmd);
          return {};
        }
        std::vector<std::string> variables;
        std::stringstream vars(match[1].str());
        std::string item;
        while (std::getline(vars, item, ',')) {
          variables.push_back(StringUtils::trim(item));
        }
        const std::string iterable = StringUtils::trim(match[2].str());
        auto body = parseNodes(tokens, pos, {"endfor"});
        if (pos < tokens.size()) {
          ++pos;
        }
        return {variables, iterable, std::move(body)};
      }

      IfNode parseIf(const std::vector<Token>& tokens, size_t& pos) {
        const auto& cmd = tokens[pos].text;
        const size_t line = tokens[pos].line;
        ++pos;
        bool negated = false;
        std::string conditionPart = StringUtils::trim(cmd.substr(3));
        if (conditionPart.starts_with("not ")) {
          negated = true;
          conditionPart = StringUtils::trim(conditionPart.substr(4));
        }
        std::smatch match;
        std::string conditionExpr = conditionPart;
        if (std::regex_match(conditionPart, match, std::regex(R"(^\{\{(.+?)\}\}$)"))) {
          conditionExpr = StringUtils::trim(match[1].str());
        }
        auto thenBody = parseNodes(tokens, pos, {"else", "endif"});
        std::vector<Node> elseBody;
        if (pos < tokens.size()) {
          if (tokens[pos].text == "else") {
            ++pos;
            elseBody = parseNodes(tokens, pos, {"endif"});
          }
        }
        if (pos < tokens.size()) {
          ++pos;
        }
        return {line, conditionExpr, negated, std::move(thenBody), std::move(elseBody)};
      }

      ScopeMap buildColorsMap() {
        if (m_colorsMap) {
          return *m_colorsMap;
        }
        ScopeMap colors;
        std::unordered_set<std::string> names;
        for (const auto& [mode, modeData] : m_themeData) {
          (void)mode;
          for (const auto& [name, value] : modeData) {
            if (!value.empty()) {
              names.insert(name);
            }
          }
        }
        std::vector<std::string> sorted(names.begin(), names.end());
        std::ranges::sort(sorted);
        for (const auto& name : sorted) {
          ScopeMap modeMap;
          for (const auto& [mode, modeData] : m_themeData) {
            if (auto it = modeData.find(name); it != modeData.end()) {
              modeMap[mode] = ScopeValue(it->second);
            }
          }
          auto def = modeMap.find(m_options.defaultMode);
          if (def != modeMap.end()) {
            modeMap["default"] = def->second;
          }
          colors[name] = ScopeValue(std::move(modeMap));
        }
        m_colorsMap = colors;
        return colors;
      }

      ScopeArray getPaletteEntries(const std::string& paletteName) {
        static const std::unordered_map<std::string, std::string> paletteColorMap = {
            {"primary", "primary"}, {"secondary", "secondary"}, {"tertiary", "tertiary"},
            {"error", "error"},     {"neutral", "surface"},     {"neutral_variant", "surface_variant"},
        };

        const auto mapped = paletteColorMap.find(paletteName);
        if (mapped == paletteColorMap.end()) {
          return {};
        }

        auto modeIt = m_themeData.find(m_options.defaultMode);
        if (modeIt == m_themeData.end()) {
          return {};
        }
        auto colorIt = modeIt->second.find(mapped->second);
        if (colorIt == modeIt->second.end()) {
          return {};
        }

        const auto palette = material::TonalPalette::fromArgb(Color::fromHex(colorIt->second).toArgb());
        ScopeArray entries;
        entries.reserve(kPaletteTones.size());
        for (int tone : kPaletteTones) {
          const std::string hex = Color::fromArgb(palette.tone(static_cast<double>(tone))).toHex();
          ScopeMap toneEntry;
          toneEntry["default"] = ScopeValue(hex);
          toneEntry["dark"] = ScopeValue(hex);
          toneEntry["light"] = ScopeValue(hex);
          entries.emplace_back(std::move(toneEntry));
        }
        return entries;
      }

      void recordRead(const std::string& path) const {
        if (!m_options.reads) {
          return;
        }
        const auto root = std::string_view(path).substr(0, path.find('.'));
        if (root == "config"
            || root == "icon_theme"
            || (m_options.appearance && m_options.appearance->contains(root))) {
          m_options.reads->insert(path);
        }
      }

      ScopeValue resolveFromScope(const std::string& base, const VariableScope& scope) {
        std::stringstream ss(base);
        std::string segment;
        std::vector<std::string> parts;
        while (std::getline(ss, segment, '.')) {
          parts.push_back(segment);
        }
        if (parts.empty()) {
          return {};
        }
        recordRead(base);
        const ScopeValue* current = scope.get(parts.front());
        if (!current) {
          return {};
        }
        ScopeValue value = *current;
        for (size_t i = 1; i < parts.size(); ++i) {
          if (auto* map = std::get_if<ScopeMap>(&value.value)) {
            auto it = map->find(parts[i]);
            if (it == map->end()) {
              return {};
            }
            value = ScopeValue(it->second);
          } else if (auto* arr = std::get_if<ScopeArray>(&value.value)) {
            try {
              size_t idx = std::stoul(parts[i]);
              if (idx >= arr->size()) {
                return {};
              }
              value = ScopeValue((*arr)[idx]);
            } catch (...) {
              return {};
            }
          } else if (auto* str = std::get_if<std::string>(&value.value)) {
            if (str->size() >= 7 && (*str)[0] == '#' && kKnownFormats.contains(parts[i])) {
              return ScopeValue(filters::formatColor({Color::fromHex(*str), 1.0}, parts[i]));
            }
            return {};
          } else {
            return {};
          }
        }
        return value;
      }

      ScopeValue resolveExpressionValue(const std::string& expr, const VariableScope& scope) {
        auto parts = filters::splitPipes(expr);
        if (parts.empty()) {
          return {};
        }
        const std::string base = StringUtils::trim(parts.front());
        std::vector<std::string> filters;
        for (size_t i = 1; i < parts.size(); ++i) {
          filters.push_back(StringUtils::trim(parts[i]));
        }

        ScopeValue resolved;
        if (base == "mode") {
          resolved = ScopeValue(m_options.defaultMode);
        } else if (base == "closest_color") {
          resolved = ScopeValue(m_options.closestColor);
        } else if (base == "image") {
          resolved = ScopeValue(m_options.imagePath);
        } else if (base == "config_dir") {
          resolved = ScopeValue(m_options.configDir);
        } else if (base == "config_file") {
          resolved = ScopeValue(m_options.configFile);
        } else if (
            auto fromScope = resolveFromScope(base, scope); !std::holds_alternative<std::monostate>(fromScope.value)
        ) {
          resolved = std::move(fromScope);
        } else if (base.starts_with("colors.")) {
          resolved = ScopeValue(processColorExpression(base, filters));
          return resolved;
        } else if (base.starts_with("palettes.")) {
          resolved = ScopeValue(processPaletteExpression(base, filters));
          return resolved;
        } else {
          return ScopeValue(std::string(kUnknownPrefix) + expr + "}}");
        }

        for (const auto& filter : filters) {
          auto [name, arg] = filters::parseFilter(filter);
          if (name == "replace") {
            resolved = ScopeValue(filters::applyReplace(scopeValueToString(resolved), arg));
          } else if (name == "lower_case") {
            resolved = ScopeValue(StringUtils::toLower(scopeValueToString(resolved)));
          } else if (name == "camel_case") {
            resolved = ScopeValue(filters::toCamelCase(scopeValueToString(resolved)));
          } else if (name == "pascal_case") {
            resolved = ScopeValue(filters::toPascalCase(scopeValueToString(resolved)));
          } else if (name == "snake_case") {
            resolved = ScopeValue(filters::joinLower(scopeValueToString(resolved), "_"));
          } else if (name == "kebab_case") {
            resolved = ScopeValue(filters::joinLower(scopeValueToString(resolved), "-"));
          } else if (name == "to_color") {
            resolved = ScopeValue(scopeValueToString(resolved));
          } else if (kColorArgFilters.contains(name)) {
            try {
              filters::RichColor color = asRichColor(resolved);
              resolved = ScopeValue(filters::applyColorArgFilter(color, name, arg));
            } catch (...) {
              logFilterError(filter, base);
            }
          } else if (kSupportedFilters.contains(name)) {
            try {
              filters::RichColor color = asRichColor(resolved);
              resolved = ScopeValue(filters::applyColorFilter(color, name, arg));
            } catch (...) {
              logFilterError(filter, base);
            }
          }
        }
        return resolved;
      }

      std::string processColorExpression(const std::string& base, const std::vector<std::string>& filters) {
        std::smatch match;
        if (!std::regex_match(base, match, std::regex(R"(^colors\.([a-z_0-9]+)\.([a-z_0-9]+)\.([a-z_0-9]+)$)"))) {
          logError("invalid color '{}', expected 'colors.<name>.<mode>.<format>'", base);
          return "{{" + base + "}}";
        }
        const std::string colorName = match[1].str();
        const std::string mode = match[2].str();
        const std::string formatType = match[3].str();

        auto modeIt = m_themeData.find(mode == "default" ? m_options.defaultMode : mode);
        if (modeIt == m_themeData.end()) {
          logError("unknown color mode '{}'", mode);
          return "{{UNKNOWN:" + colorName + "." + mode + "}}";
        }
        auto colorIt = modeIt->second.find(colorName);
        if (colorIt == modeIt->second.end()) {
          logError("unknown color '{}'", colorName);
          return "{{UNKNOWN:" + colorName + "." + mode + "}}";
        }

        filters::RichColor color{Color::fromHex(colorIt->second), 1.0};
        for (const auto& filterStr : filters) {
          auto [name, arg] = filters::parseFilter(filterStr);
          if (name == "replace") {
            return filters::applyReplace(filters::formatColor(color, formatType), arg);
          }
          if (name == "lower_case") {
            return StringUtils::toLower(filters::formatColor(color, formatType));
          }
          if (name == "camel_case") {
            return filters::toCamelCase(filters::formatColor(color, formatType));
          }
          if (name == "pascal_case") {
            return filters::toPascalCase(filters::formatColor(color, formatType));
          }
          if (name == "snake_case") {
            return filters::joinLower(filters::formatColor(color, formatType), "_");
          }
          if (name == "kebab_case") {
            return filters::joinLower(filters::formatColor(color, formatType), "-");
          }
          if (name == "to_color") {
            continue;
          }

          if (kColorArgFilters.contains(name)) {
            try {
              color = filters::applyColorArgFilter(color, name, arg);
            } catch (...) {
              logFilterError(filterStr, base);
              return "{{" + base + "}}";
            }
          } else if (kSupportedFilters.contains(name)) {
            try {
              color = filters::applyColorFilter(color, name, arg);
            } catch (...) {
              logFilterError(filterStr, base);
              return "{{" + base + "}}";
            }
          }
        }
        return filters::formatColor(color, formatType);
      }

      // Direct palette tone access: palettes.<family>.<tone>.<format>
      // Tone can be a plain integer (40) or underscore-prefixed (_40) for matugen compatibility.
      std::string processPaletteExpression(const std::string& base, const std::vector<std::string>& filters) {
        static const std::unordered_map<std::string, std::string> paletteColorMap = {
            {"primary", "primary"}, {"secondary", "secondary"}, {"tertiary", "tertiary"},
            {"error", "error"},     {"neutral", "surface"},     {"neutral_variant", "surface_variant"},
        };

        std::smatch match;
        if (!std::regex_match(base, match, std::regex(R"(^palettes\.([a-z_]+)\.(_?\d+)\.([a-z_]+)$)"))) {
          logError("invalid palette color '{}', expected 'palettes.<family>.<tone>.<format>'", base);
          return "{{" + base + "}}";
        }
        const std::string family = match[1].str();
        std::string toneStr = match[2].str();
        const std::string formatType = match[3].str();

        if (toneStr.starts_with('_')) {
          toneStr = toneStr.substr(1);
        }

        const auto mapped = paletteColorMap.find(family);
        if (mapped == paletteColorMap.end()) {
          logError("unknown palette '{}'", family);
          return "{{UNKNOWN:" + family + "}}";
        }

        auto modeIt = m_themeData.find(m_options.defaultMode);
        if (modeIt == m_themeData.end()) {
          logError("unknown color mode '{}'", m_options.defaultMode);
          return "{{UNKNOWN:" + family + "}}";
        }
        auto colorIt = modeIt->second.find(mapped->second);
        if (colorIt == modeIt->second.end()) {
          logError("unknown color '{}'", mapped->second);
          return "{{UNKNOWN:" + family + "}}";
        }

        int tone = 0;
        try {
          tone = std::stoi(toneStr);
        } catch (...) {
          logError("invalid palette tone '{}'", toneStr);
          return "{{" + base + "}}";
        }

        const auto palette = material::TonalPalette::fromArgb(Color::fromHex(colorIt->second).toArgb());
        filters::RichColor color{Color::fromArgb(palette.tone(static_cast<double>(tone))), 1.0};

        for (const auto& filterStr : filters) {
          auto [name, arg] = filters::parseFilter(filterStr);
          if (name == "replace") {
            return filters::applyReplace(filters::formatColor(color, formatType), arg);
          }
          if (name == "lower_case") {
            return StringUtils::toLower(filters::formatColor(color, formatType));
          }
          if (name == "camel_case") {
            return filters::toCamelCase(filters::formatColor(color, formatType));
          }
          if (name == "pascal_case") {
            return filters::toPascalCase(filters::formatColor(color, formatType));
          }
          if (name == "snake_case") {
            return filters::joinLower(filters::formatColor(color, formatType), "_");
          }
          if (name == "kebab_case") {
            return filters::joinLower(filters::formatColor(color, formatType), "-");
          }
          if (name == "to_color") {
            continue;
          }

          if (kColorArgFilters.contains(name)) {
            try {
              color = filters::applyColorArgFilter(color, name, arg);
            } catch (...) {
              logFilterError(filterStr, base);
              return "{{" + base + "}}";
            }
          } else if (kSupportedFilters.contains(name)) {
            try {
              color = filters::applyColorFilter(color, name, arg);
            } catch (...) {
              logFilterError(filterStr, base);
              return "{{" + base + "}}";
            }
          }
        }
        return filters::formatColor(color, formatType);
      }

      std::string resolveText(const TextNode& node, const VariableScope& scope) {
        const std::string& input = node.text;
        m_line = node.line;
        std::string output;
        size_t last = 0;
        for (auto it = std::sregex_iterator(input.begin(), input.end(), kExprRegex); it != std::sregex_iterator();
             ++it) {
          const auto literal = std::string_view(input).substr(last, static_cast<size_t>(it->position()) - last);
          output += literal;
          // Expressions never span lines, so only the text between them advances the line.
          m_line += countLines(literal);
          const std::string expr = StringUtils::trim((*it)[1].str());
          output += scopeValueToString(resolveExpressionValue(expr, scope));
          last = static_cast<size_t>(it->position() + it->length());
        }
        output.append(input, last, std::string::npos);
        return output;
      }

      ScopeArray resolveIterable(const std::string& expr, const VariableScope& scope) {
        std::smatch match;
        if (std::regex_match(expr, match, std::regex(R"(^(-?\d+)\.\.(-?\d+)$)"))) {
          ScopeArray out;
          const int start = std::stoi(match[1].str());
          const int end = std::stoi(match[2].str());
          for (int i = start; i < end; ++i) {
            out.emplace_back(i);
          }
          return out;
        }
        if (expr == "colors") {
          ScopeArray out;
          auto colors = buildColorsMap();
          std::vector<std::string> keys;
          keys.reserve(colors.size());
          for (const auto& [name, _value] : colors) {
            keys.push_back(name);
          }
          std::ranges::sort(keys);
          for (const auto& key : keys) {
            ScopeMap pair;
            pair["key"] = ScopeValue(key);
            pair["value"] = colors[key];
            out.emplace_back(std::move(pair));
          }
          return out;
        }
        if (expr.starts_with("palettes.")) {
          return getPaletteEntries(expr.substr(std::string("palettes.").size()));
        }
        recordRead(expr);
        if (const auto* value = scope.get(expr)) {
          if (const auto* arr = std::get_if<ScopeArray>(&value->value)) {
            return *arr;
          }
          if (const auto* map = std::get_if<ScopeMap>(&value->value)) {
            ScopeArray out;
            for (const auto& [key, val] : *map) {
              ScopeMap pair;
              pair["key"] = ScopeValue(key);
              pair["value"] = val;
              out.emplace_back(std::move(pair));
            }
            return out;
          }
        }
        return {};
      }

      std::string evaluateNodes(const std::vector<Node>& nodes, VariableScope& scope) {
        std::string out;
        for (const auto& node : nodes) {
          if (const auto* text = std::get_if<TextNode>(&node)) {
            out += resolveText(*text, scope);
          } else if (const auto* loop = std::get_if<ForNode>(&node)) {
            out += evaluateFor(*loop, scope);
          } else if (const auto* cond = std::get_if<IfNode>(&node)) {
            out += evaluateIf(*cond, scope);
          }
        }
        return out;
      }

      std::string evaluateFor(const ForNode& node, VariableScope& scope) {
        auto iterable = resolveIterable(node.iterable, scope);
        if (iterable.empty()) {
          return "";
        }
        std::string out;
        const int total = static_cast<int>(iterable.size());
        for (int index = 0; index < total; ++index) {
          ScopeMap loopMeta;
          loopMeta["index"] = ScopeValue(index);
          loopMeta["first"] = ScopeValue(index == 0);
          loopMeta["last"] = ScopeValue(index == total - 1);
          scope.push({{"loop", ScopeValue(loopMeta)}});
          const ScopeValue& item = iterable[static_cast<size_t>(index)];
          if (const auto* pair = std::get_if<ScopeMap>(&item.value);
              pair && pair->contains("key") && pair->contains("value")) {
            if (node.variables.size() >= 2) {
              scope.set(node.variables[0], pair->at("key"));
              scope.set(node.variables[1], pair->at("value"));
            } else if (!node.variables.empty()) {
              scope.set(node.variables[0], pair->at("key"));
            }
          } else if (!node.variables.empty()) {
            scope.set(node.variables[0], item);
          }
          out += evaluateNodes(node.body, scope);
          scope.pop();
        }
        return out;
      }

      std::string evaluateIf(const IfNode& node, VariableScope& scope) {
        m_line = node.line;
        ScopeValue value = resolveExpressionValue(node.conditionExpr, scope);
        bool truthy = isTruthy(value);
        if (node.negated) {
          truthy = !truthy;
        }
        return truthy ? evaluateNodes(node.thenBody, scope) : evaluateNodes(node.elseBody, scope);
      }
    };

  } // namespace

  TemplateEngine::TemplateEngine(ThemeData themeData) : TemplateEngine(std::move(themeData), Options{}) {}

  TemplateEngine::TemplateEngine(ThemeData themeData, Options options)
      : m_themeData(std::move(themeData)), m_options(std::move(options)) {}

  TemplateEngine::ThemeData TemplateEngine::makeThemeData(const GeneratedPalette& palette) {
    ThemeData data;
    auto fill = [](const std::unordered_map<std::string, uint32_t>& src, ModeMap& out) {
      for (const auto& [key, value] : src) {
        out[key] = Color::fromArgb(value).toHex();
      }
    };
    fill(palette.dark, data["dark"]);
    fill(palette.light, data["light"]);
    return data;
  }

  RenderResult TemplateEngine::render(std::string_view templateText) {
    return EngineImpl(m_themeData, m_options).render(templateText);
  }

  RenderFileResult
  TemplateEngine::renderFile(const std::filesystem::path& inputPath, const std::filesystem::path& outputPath) {
    return EngineImpl(m_themeData, m_options).renderFile(inputPath, outputPath);
  }

} // namespace pollen::desktop::theme
