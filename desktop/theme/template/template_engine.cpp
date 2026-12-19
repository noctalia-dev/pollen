#include "theme/template/template_engine.h"

#include "config/atomic_file.h"
#include "config/toml.h" // IWYU pragma: keep
#include "core/log.h"
#include "system/process/process.h"
#include "theme/color.h"
#include "theme/firefox_theme/firefox_theme.h"
#include "theme/hook_runner.h"
#include "theme/kde_color_scheme.h"
#include "theme/material/dynamic_scheme.h"
#include "theme/palette.h"
#include "theme/template/template_filters.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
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

namespace noctalia::theme {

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
    constexpr std::array<std::string_view, 2> kTemplateModes = {"dark", "light"};

    struct InputPathModes {
      std::string dark;
      std::string light;
    };

    struct ParsedTemplateEntry {
      std::string name;
      std::string inputPath;
      std::vector<std::string> outputPaths;
      // Rendered like hooks, then run via sh -lc; non-comment stdout lines become extra output paths.
      std::string outputPathDynamic;
      std::string inputPathDynamic;
      std::string compareTo;
      std::vector<filters::CompareColorEntry> colorsToCompare;
      std::string preHook;
      std::string postHook;
      std::string postAction;
      // When set, skip outputs if this path does not exist (explicit install check).
      std::string requiresPath;
      // When true, skip each output whose inferred client config root is missing.
      bool gateOutputsByClientRoot = false;
      int index = 0;
      // False runs post_hook inline, after every background hook started so far has
      // finished. For entries whose hook must not overlap with another one.
      bool hookAsync = true;
    };

    std::optional<std::filesystem::path> inferClientConfigRoot(const std::filesystem::path& outputPath) {
      std::vector<std::filesystem::path> parts;
      parts.reserve(16);
      for (const auto& part : outputPath) {
        if (!part.empty() && part != std::filesystem::path(".")) {
          parts.push_back(part);
        }
      }

      for (std::size_t i = 0; i + 3 < parts.size(); ++i) {
        if (parts[i] == ".var" && parts[i + 1] == "app" && parts[i + 3] == "config") {
          std::filesystem::path root;
          for (std::size_t j = 0; j <= i + 3; ++j) {
            root /= parts[j];
          }
          return root;
        }
      }

      std::filesystem::path current = outputPath.parent_path();
      while (!current.empty() && current != current.root_path()) {
        if (current.filename() == "themes") {
          std::filesystem::path parent = current.parent_path();
          const auto grandparent = parent.parent_path();
          if (parent.filename() == "extensions" || grandparent.filename() == "extensions") {
            std::filesystem::path walk = current;
            while (!walk.empty() && walk.filename() != "extensions") {
              walk = walk.parent_path();
            }
            if (walk.filename() == "extensions") {
              return walk.parent_path();
            }
          }
          return parent;
        }
        current = current.parent_path();
      }
      return std::nullopt;
    }

    bool pathExists(const std::filesystem::path& path) {
      std::error_code ec;
      return std::filesystem::exists(path, ec);
    }

    void markMultiClientGatedEntries(std::vector<ParsedTemplateEntry>& entries) {
      std::unordered_map<std::string, std::unordered_set<std::string>> rootsByInputKey;
      for (const ParsedTemplateEntry& entry : entries) {
        if (entry.inputPath.empty()) {
          continue;
        }
        for (const std::string& output : entry.outputPaths) {
          if (auto root = inferClientConfigRoot(std::filesystem::path(output))) {
            rootsByInputKey[entry.inputPath].insert(root->string());
          }
        }
      }

      for (ParsedTemplateEntry& entry : entries) {
        if (entry.inputPath.empty()) {
          continue;
        }
        const auto it = rootsByInputKey.find(entry.inputPath);
        if (it != rootsByInputKey.end() && it->second.size() > 1) {
          entry.gateOutputsByClientRoot = true;
        }
      }
    }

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
        if (m_options.configTable) {
          ScopeMap rootVars;
          rootVars["config"] = tomlToScopeValue(*m_options.configTable);
          rootVars["icon_theme"] = ScopeValue(m_options.iconTheme);
          scope.push(std::move(rootVars));
        }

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
        auto rendered = render(buffer.str());
        result.errorCount = rendered.errorCount;
        if (rendered.errorCount > 0) {
          if (m_options.verbose) {
            kLog.warn(
                "failed to render template {} -> {}: {} template error(s); output not written", inputPath.string(),
                outputPath.string(), rendered.errorCount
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
      using Token = std::variant<std::string, std::pair<std::string, std::string>>;

      TemplateEngine::ThemeData m_themeData;
      TemplateEngine::Options m_options;
      int m_errorCount = 0;
      std::optional<ScopeMap> m_colorsMap;

      void logError() { ++m_errorCount; }

      std::vector<Token> tokenize(std::string_view text) const {
        std::vector<Token> tokens;
        std::string input(text);
        size_t lastEnd = 0;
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
            tokens.emplace_back(input.substr(lastEnd, adjustedStart - lastEnd));
          }
          tokens.emplace_back(std::make_pair(std::string("block"), StringUtils::trim((*it)[1].str())));
          lastEnd = adjustedEnd;
        }
        if (lastEnd < input.size()) {
          tokens.emplace_back(input.substr(lastEnd));
        }
        return tokens;
      }

      std::vector<Node>
      parseNodes(const std::vector<Token>& tokens, size_t& pos, const std::unordered_set<std::string>& stopKeywords) {
        std::vector<Node> nodes;
        while (pos < tokens.size()) {
          if (const auto* text = std::get_if<std::string>(&tokens[pos])) {
            if (!text->empty()) {
              nodes.emplace_back(TextNode{*text});
            }
            ++pos;
            continue;
          }
          const auto& cmd = std::get<std::pair<std::string, std::string>>(tokens[pos]).second;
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
        const auto& cmd = std::get<std::pair<std::string, std::string>>(tokens[pos]).second;
        ++pos;
        std::smatch match;
        if (!std::regex_match(cmd, match, std::regex(R"(^for\s+(.+?)\s+in\s+(.+)$)"))) {
          logError();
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
        const auto& cmd = std::get<std::pair<std::string, std::string>>(tokens[pos]).second;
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
          const auto& stopCmd = std::get<std::pair<std::string, std::string>>(tokens[pos]).second;
          if (StringUtils::trim(stopCmd) == "else") {
            ++pos;
            elseBody = parseNodes(tokens, pos, {"endif"});
          }
        }
        if (pos < tokens.size()) {
          ++pos;
        }
        return {conditionExpr, negated, std::move(thenBody), std::move(elseBody)};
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
              logError();
            }
          } else if (kSupportedFilters.contains(name)) {
            try {
              filters::RichColor color = asRichColor(resolved);
              resolved = ScopeValue(filters::applyColorFilter(color, name, arg));
            } catch (...) {
              logError();
            }
          }
        }
        return resolved;
      }

      std::string processColorExpression(const std::string& base, const std::vector<std::string>& filters) {
        std::smatch match;
        if (!std::regex_match(base, match, std::regex(R"(^colors\.([a-z_0-9]+)\.([a-z_0-9]+)\.([a-z_0-9]+)$)"))) {
          logError();
          return "{{" + base + "}}";
        }
        const std::string colorName = match[1].str();
        const std::string mode = match[2].str();
        const std::string formatType = match[3].str();

        auto modeIt = m_themeData.find(mode == "default" ? m_options.defaultMode : mode);
        if (modeIt == m_themeData.end()) {
          logError();
          return "{{UNKNOWN:" + colorName + "." + mode + "}}";
        }
        auto colorIt = modeIt->second.find(colorName);
        if (colorIt == modeIt->second.end()) {
          logError();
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
              logError();
              return "{{" + base + "}}";
            }
          } else if (kSupportedFilters.contains(name)) {
            try {
              color = filters::applyColorFilter(color, name, arg);
            } catch (...) {
              logError();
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
          logError();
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
          logError();
          return "{{UNKNOWN:" + family + "}}";
        }

        auto modeIt = m_themeData.find(m_options.defaultMode);
        if (modeIt == m_themeData.end()) {
          logError();
          return "{{UNKNOWN:" + family + "}}";
        }
        auto colorIt = modeIt->second.find(mapped->second);
        if (colorIt == modeIt->second.end()) {
          logError();
          return "{{UNKNOWN:" + family + "}}";
        }

        int tone = 0;
        try {
          tone = std::stoi(toneStr);
        } catch (...) {
          logError();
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
              logError();
              return "{{" + base + "}}";
            }
          } else if (kSupportedFilters.contains(name)) {
            try {
              color = filters::applyColorFilter(color, name, arg);
            } catch (...) {
              logError();
              return "{{" + base + "}}";
            }
          }
        }
        return filters::formatColor(color, formatType);
      }

      std::string resolveText(std::string_view text, const VariableScope& scope) {
        std::string input(text);
        std::string output;
        size_t last = 0;
        for (auto it = std::sregex_iterator(input.begin(), input.end(), kExprRegex); it != std::sregex_iterator();
             ++it) {
          output.append(input, last, static_cast<size_t>(it->position()) - last);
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
            out += resolveText(text->text, scope);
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

  namespace {

    material::Variant customColorVariant(std::string_view schemeType) {
      if (schemeType == "tonal-spot") {
        return material::Variant::TonalSpot;
      }
      if (schemeType == "fruit-salad") {
        return material::Variant::FruitSalad;
      }
      if (schemeType == "rainbow") {
        return material::Variant::Rainbow;
      }
      if (schemeType == "monochrome") {
        return material::Variant::Monochrome;
      }
      return material::Variant::Content;
    }

    std::string harmonizeHex(std::string_view srcHex, std::string_view targetHex) {
      const Color src = Color::fromHex(srcHex);
      const Color target = Color::fromHex(targetHex);
      material::Hct srcHct(src.toArgb());
      material::Hct targetHct(target.toArgb());
      double diff = targetHct.hue() - srcHct.hue();
      if (diff > 180.0) {
        diff -= 360.0;
      } else if (diff < -180.0) {
        diff += 360.0;
      }
      double rotation = std::min(std::fabs(diff) * 0.5, 15.0);
      if (diff < 0.0) {
        rotation = -rotation;
      }
      material::Hct result(std::fmod(srcHct.hue() + rotation + 360.0, 360.0), srcHct.chroma(), srcHct.tone());
      return Color::fromArgb(result.argb()).toHex();
    }

    std::vector<filters::CompareColorEntry> parseColorsToCompare(const toml::node* node) {
      std::vector<filters::CompareColorEntry> out;
      const toml::array* arr = node == nullptr ? nullptr : node->as_array();
      if (arr == nullptr) {
        return out;
      }
      for (const auto& item : *arr) {
        const toml::table* tbl = item.as_table();
        if (tbl == nullptr) {
          continue;
        }
        const auto* name = tbl->get_as<std::string>("name");
        const auto* color = tbl->get_as<std::string>("color");
        if (name && color) {
          out.push_back(filters::CompareColorEntry{name->get(), color->get()});
        }
      }
      return out;
    }

    std::optional<InputPathModes> parseInputPathModes(const toml::table& tpl) {
      const toml::table* tbl = tpl["input_path_modes"].as_table();
      if (tbl == nullptr) {
        return std::nullopt;
      }
      const auto* dark = tbl->get_as<std::string>("dark");
      const auto* light = tbl->get_as<std::string>("light");
      if (!dark || !light) {
        return std::nullopt;
      }
      return InputPathModes{.dark = dark->get(), .light = light->get()};
    }

    std::vector<std::string> parseOutputPaths(const toml::node* node) {
      std::vector<std::string> out;
      if (node == nullptr) {
        return out;
      }
      if (const toml::value<std::string>* str = node->as_string()) {
        out.push_back(str->get());
        return out;
      }
      const toml::array* arr = node->as_array();
      if (arr == nullptr) {
        return out;
      }
      out.reserve(arr->size());
      for (const auto& item : *arr) {
        if (const toml::value<std::string>* str = item.as_string()) {
          out.push_back(str->get());
        }
      }
      return out;
    }

    // Expand a leading XDG base-directory token (e.g. "$XDG_CONFIG_HOME") to its
    // value per the XDG Base Directory spec: the env var if set, else the
    // spec-defined default under $HOME. Naming the spec variable directly keeps
    // output paths spec-correct instead of baking in a "~/.config" fallback that
    // ignores a relocated config/data/cache home. If the base can't be resolved
    // (no env var and no $HOME), the token is left intact so the bad path
    // surfaces rather than silently landing somewhere wrong.
    std::string expandXdgBaseDir(const std::string& path) {
      struct XdgBase {
        std::string_view token;
        std::string_view envVar;
        std::string_view homeDefault; // relative to $HOME
      };
      static constexpr std::array<XdgBase, 4> kBases = {{
          {"$XDG_CONFIG_HOME", "XDG_CONFIG_HOME", ".config"},
          {"$XDG_DATA_HOME", "XDG_DATA_HOME", ".local/share"},
          {"$XDG_STATE_HOME", "XDG_STATE_HOME", ".local/state"},
          {"$XDG_CACHE_HOME", "XDG_CACHE_HOME", ".cache"},
      }};
      for (const XdgBase& b : kBases) {
        if (!path.starts_with(b.token)) {
          continue;
        }
        if (path.size() != b.token.size() && path[b.token.size()] != '/') {
          continue;
        }
        std::string base;
        if (const char* env = std::getenv(std::string(b.envVar).c_str()); env != nullptr && env[0] != '\0') {
          base = env;
        } else if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
          base = std::string(home) + "/" + std::string(b.homeDefault);
        } else {
          return path;
        }
        return base + path.substr(b.token.size());
      }
      return path;
    }

    std::filesystem::path resolveConfigPath(const std::filesystem::path& configPath, const std::string& path) {
      std::filesystem::path expanded = FileUtils::expandUserPath(expandXdgBaseDir(path));
      if (expanded.is_absolute()) {
        return expanded;
      }
      const std::filesystem::path base =
          configPath.has_parent_path() ? configPath.parent_path() : std::filesystem::path{};
      return base / expanded;
    }

    void appendPathsFromDynamicStdout(
        const std::filesystem::path& configPath, std::vector<std::string>& outputs, const std::string& stdoutText
    ) {
      std::string_view remaining(stdoutText);
      while (!remaining.empty()) {
        const std::size_t nl = remaining.find('\n');
        const std::string_view line = nl == std::string_view::npos ? remaining : remaining.substr(0, nl);
        remaining = nl == std::string_view::npos ? std::string_view{} : remaining.substr(nl + 1);
        std::string trimmed = StringUtils::trim(line);
        if (trimmed.empty() || trimmed.front() == '#') {
          continue;
        }
        outputs.push_back(resolveConfigPath(configPath, trimmed).string());
      }
    }

    std::optional<ParsedTemplateEntry> parseTemplateEntry(
        const std::filesystem::path& configPath, std::string_view name, const toml::table& tpl,
        std::string_view defaultMode
    ) {
      std::string inputPath;
      if (const auto modes = parseInputPathModes(tpl)) {
        inputPath = defaultMode == "light" ? modes->light : modes->dark;
      } else if (const auto* input = tpl.get_as<std::string>("input_path")) {
        inputPath = input->get();
      }

      std::string inputPathDynamic;
      if (const auto* ipd = tpl.get_as<std::string>("input_path_dynamic")) {
        inputPathDynamic = ipd->get();
      }

      if (inputPath.empty() && inputPathDynamic.empty()) {
        return std::nullopt;
      }

      ParsedTemplateEntry entry;
      entry.name = std::string(name);

      if (!inputPath.empty()) {
        entry.inputPath = resolveConfigPath(configPath, inputPath).string();
      }

      entry.inputPathDynamic = inputPathDynamic;
      entry.outputPaths = parseOutputPaths(tpl.get("output_path"));
      for (std::string& output : entry.outputPaths) {
        output = resolveConfigPath(configPath, output).string();
      }
      entry.colorsToCompare = parseColorsToCompare(tpl.get("colors_to_compare"));

      if (const auto* compareTo = tpl.get_as<std::string>("compare_to")) {
        entry.compareTo = compareTo->get();
      }
      if (const auto* preHook = tpl.get_as<std::string>("pre_hook")) {
        entry.preHook = preHook->get();
      }
      if (const auto* postHook = tpl.get_as<std::string>("post_hook")) {
        entry.postHook = postHook->get();
      }
      if (const auto* postAction = tpl.get_as<std::string>("post_action")) {
        entry.postAction = postAction->get();
      }
      if (const auto* opd = tpl.get_as<std::string>("output_path_dynamic")) {
        entry.outputPathDynamic = opd->get();
      }
      if (const auto* requiresPath = tpl.get_as<std::string>("requires_path")) {
        entry.requiresPath = resolveConfigPath(configPath, requiresPath->get()).string();
      }
      if (const auto* index = tpl.get_as<int64_t>("index")) {
        entry.index = static_cast<int>(index->get());
      }
      if (const auto* hookAsync = tpl.get_as<bool>("hook_async")) {
        entry.hookAsync = hookAsync->get();
      }
      return entry;
    }

    bool shouldSkipTemplateOutput(const ParsedTemplateEntry& entry, const std::string& outputPath) {
      if (!entry.requiresPath.empty()) {
        return !pathExists(entry.requiresPath);
      }
      if (!entry.gateOutputsByClientRoot) {
        return false;
      }
      const auto root = inferClientConfigRoot(std::filesystem::path(outputPath));
      if (!root) {
        return false;
      }
      return !pathExists(*root);
    }

  } // namespace

  bool TemplateEngine::processConfigFile(const std::filesystem::path& configPath) {
    auto cancelRequested = [this] { return m_options.cancelRequested && m_options.cancelRequested(); };
    if (cancelRequested()) {
      return true;
    }

    toml::table root;
    try {
      root = toml::parse_file(configPath.string());
    } catch (const toml::parse_error&) {
      return false;
    }

    return processConfigTable(root, configPath);
  }

  bool TemplateEngine::processConfigTable(const toml::table& root, const std::filesystem::path& configPath) {
    if (m_options.cancelRequested && m_options.cancelRequested()) {
      return true;
    }

    applyCustomColors(root);
    return processConfigTemplates(root, configPath);
  }

  void TemplateEngine::applyCustomColors(const toml::table& root) {
    if (const toml::table* config = root["config"].as_table()) {
      if (const toml::table* customColors = (*config)["custom_colors"].as_table()) {
        std::string sourceHex;
        if (auto modeIt = m_themeData.find(m_options.defaultMode); modeIt != m_themeData.end()) {
          if (auto it = modeIt->second.find("primary"); it != modeIt->second.end()) {
            sourceHex = it->second;
          } else if (auto it2 = modeIt->second.find("source_color"); it2 != modeIt->second.end()) {
            sourceHex = it2->second;
          }
        }

        for (const auto& [nameNode, valueNode] : *customColors) {
          const std::string name = std::string(nameNode.str());
          std::string darkHex;
          std::string lightHex;
          bool blend = true;

          if (const auto* str = valueNode.as_string()) {
            darkHex = str->get();
            lightHex = darkHex;
          } else if (const auto* tbl = valueNode.as_table()) {
            const auto* colorPtr = tbl->get_as<std::string>("color");
            const auto* colorDarkPtr = tbl->get_as<std::string>("color_dark");
            const auto* colorLightPtr = tbl->get_as<std::string>("color_light");
            const std::string base = colorPtr ? colorPtr->get() : std::string{};
            const std::string darkOverride = colorDarkPtr ? colorDarkPtr->get() : std::string{};
            const std::string lightOverride = colorLightPtr ? colorLightPtr->get() : std::string{};
            // Per mode: prefer its own override, then the shared color, then the other mode.
            auto pick = [](std::initializer_list<const std::string*> candidates) {
              for (const std::string* c : candidates) {
                if (!c->empty()) {
                  return *c;
                }
              }
              return std::string{};
            };
            darkHex = pick({&darkOverride, &base, &lightOverride});
            lightHex = pick({&lightOverride, &base, &darkOverride});
            if (const auto* blendValue = tbl->get_as<bool>("blend")) {
              blend = blendValue->get();
            }
          } else {
            continue;
          }

          // pick() ties dark/light emptiness together, so this also guards lightHex.
          if (darkHex.empty()) {
            continue;
          }

          for (std::string_view mode : kTemplateModes) {
            const std::string& colorHex = (mode == "dark") ? darkHex : lightHex;
            const std::string paletteHex = (blend && !sourceHex.empty()) ? harmonizeHex(colorHex, sourceHex) : colorHex;
            const auto palette = material::primaryPalette(
                material::Hct(Color::fromHex(paletteHex).toArgb()), customColorVariant(m_options.schemeType)
            );

            auto& modeData = m_themeData[std::string(mode)];
            modeData[name + "_source"] = colorHex;
            modeData[name + "_value"] = colorHex;
            if (mode == "dark") {
              modeData[name] = Color::fromArgb(palette.tone(80.0)).toHex();
              modeData["on_" + name] = Color::fromArgb(palette.tone(20.0)).toHex();
              modeData[name + "_container"] = Color::fromArgb(palette.tone(30.0)).toHex();
              modeData["on_" + name + "_container"] = Color::fromArgb(palette.tone(90.0)).toHex();
            } else {
              modeData[name] = Color::fromArgb(palette.tone(40.0)).toHex();
              modeData["on_" + name] = Color::fromArgb(palette.tone(100.0)).toHex();
              modeData[name + "_container"] = Color::fromArgb(palette.tone(90.0)).toHex();
              modeData["on_" + name + "_container"] = Color::fromArgb(palette.tone(10.0)).toHex();
            }
          }
        }
      }
    }
  }

  bool TemplateEngine::processConfigTemplates(const toml::table& root, const std::filesystem::path& configPath) {
    auto cancelRequested = [this] { return m_options.cancelRequested && m_options.cancelRequested(); };
    if (cancelRequested()) {
      return true;
    }

    const toml::table* templates = root["templates"].as_table();
    if (templates == nullptr) {
      return true;
    }

    std::vector<ParsedTemplateEntry> entries;
    entries.reserve(templates->size());
    for (const auto& [templateName, templateNode] : *templates) {
      if (!m_options.enabledTemplates.empty()
          && !m_options.enabledTemplates.contains(std::string(templateName.str()))) {
        continue;
      }
      const toml::table* tpl = templateNode.as_table();
      if (tpl == nullptr) {
        continue;
      }
      if (auto entry = parseTemplateEntry(configPath, templateName.str(), *tpl, m_options.defaultMode)) {
        entries.push_back(std::move(*entry));
      }
    }
    std::ranges::stable_sort(entries, {}, &ParsedTemplateEntry::index);
    markMultiClientGatedEntries(entries);

    bool ok = true;
    for (const ParsedTemplateEntry& entry : entries) {
      if (cancelRequested()) {
        return ok;
      }

      std::string closestColor;
      if (!entry.compareTo.empty() && !entry.colorsToCompare.empty()) {
        Options compareOptions = m_options;
        compareOptions.closestColor.clear();
        compareOptions.configDir = configPath.has_parent_path() ? configPath.parent_path().string() : "";
        compareOptions.configFile = configPath.string();
        const auto compareRendered = EngineImpl(m_themeData, compareOptions).render(entry.compareTo);
        if (compareRendered.errorCount == 0) {
          closestColor = filters::findClosestColor(compareRendered.text, entry.colorsToCompare);
        }
      }

      Options renderOptions = m_options;
      renderOptions.closestColor = closestColor;
      renderOptions.configDir = configPath.has_parent_path() ? configPath.parent_path().string() : "";
      renderOptions.configFile = configPath.string();

      // Dynamic path commands are user commands too, so the shutdown flag bounds them like hooks.
      process::RunOptions pathCommandOptions;
      pathCommandOptions.cancel = renderOptions.hookCancel;

      std::string effectiveInput = entry.inputPath;
      if (!entry.inputPathDynamic.empty()) {
        const auto cmdRendered = EngineImpl(m_themeData, renderOptions).render(entry.inputPathDynamic);
        if (cmdRendered.errorCount == 0 && !cmdRendered.text.empty()) {
          const auto dynResult = process::runSync(cmdRendered.text, pathCommandOptions);
          if (dynResult.exitCode == 0) {
            std::vector<std::string> dynamicInputs;
            appendPathsFromDynamicStdout(configPath, dynamicInputs, dynResult.out);

            if (!dynamicInputs.empty()) {
              effectiveInput = dynamicInputs.front();
            }
          }
        }
      }

      std::vector<std::string> effectiveOutputs = entry.outputPaths;
      if (!entry.outputPathDynamic.empty()) {
        const auto cmdRendered = EngineImpl(m_themeData, renderOptions).render(entry.outputPathDynamic);
        if (cmdRendered.errorCount == 0 && !cmdRendered.text.empty()) {
          const auto dynResult = process::runSync(cmdRendered.text, pathCommandOptions);
          if (dynResult.exitCode == 0) {
            appendPathsFromDynamicStdout(configPath, effectiveOutputs, dynResult.out);
          }
        }
      }

      auto runHook = [&](const std::string& hook, bool async) {
        if (hook.empty() || cancelRequested()) {
          return;
        }

        const auto hookRendered = EngineImpl(m_themeData, renderOptions).render(hook);
        if (hookRendered.errorCount != 0 || hookRendered.text.empty()) {
          return;
        }

        HookRunner::FailureCallback onFailure;
        if (renderOptions.hookWarningCallback) {
          onFailure = [callback = renderOptions.hookWarningCallback, name = entry.name](const std::string& message) {
            const std::string diagnostic = StringUtils::trim(message);
            if (diagnostic.starts_with("Warning:")) {
              callback(std::format("{}: {}", name, diagnostic));
            }
          };
        }
        if (async && renderOptions.hookRunner != nullptr) {
          renderOptions.hookRunner->enqueue(hookRendered.text, renderOptions.generation, std::move(onFailure));
        } else {
          // A started hook is allowed to finish (a supersede waits it out; killing
          // mid-write could corrupt an app's config). Only the shutdown flag, raised
          // after the caller's grace period, terminates its process group.
          process::RunOptions opts;
          opts.cancel = renderOptions.hookCancel;
          const process::RunResult result = process::runSync(hookRendered.text, opts);
          if (!result && !(renderOptions.hookCancel && renderOptions.hookCancel->load())) {
            const std::string message = result.err.empty()
                ? std::format("hook failed with exit code {}", result.exitCode)
                : StringUtils::trim(result.err);
            kLog.warn("hook for template {} failed: {}", entry.name, message);
            if (onFailure) {
              onFailure(message);
            }
          }
        }
      };

      auto runPostAction = [&] {
        if (entry.postAction.empty()) {
          return true;
        }
        if (entry.postAction != "kde-color-scheme" && entry.postAction != kFirefoxThemePostAction) {
          kLog.warn("unknown post action '{}' for template {}", entry.postAction, entry.name);
          return false;
        }
        if (effectiveOutputs.size() != 1) {
          kLog.warn(
              "post action '{}' for template {} requires exactly one output, got {}", entry.postAction, entry.name,
              effectiveOutputs.size()
          );
          return false;
        }

        if (entry.postAction == "kde-color-scheme") {
          const KdeColorSchemeApplyResult result = applyKdeColorScheme(effectiveOutputs.front());
          if (!result.success) {
            kLog.warn("post action '{}' for template {} failed: {}", entry.postAction, entry.name, result.error);
            return false;
          }
          if (!result.notificationError.empty()) {
            kLog.warn("applied KDE color scheme but failed to notify applications: {}", result.notificationError);
          }
          return true;
        }

        const FirefoxThemeApplyResult result = applyFirefoxTheme(effectiveOutputs.front(), m_options.defaultMode);
        if (!result.success) {
          kLog.warn("post action '{}' for template {} failed: {}", entry.postAction, entry.name, result.error);
          return false;
        }
        if (!result.warning.empty()) {
          kLog.warn("firefox-theme post action for template {}: {}", entry.name, result.warning);
        }
        return true;
      };

      const bool hasOutputs = !effectiveOutputs.empty();
      if (hasOutputs) {
        runHook(entry.preHook, /*async=*/false);
      }

      bool outputsOk = true;
      bool anyWrote = false;
      for (const std::string& outputPath : effectiveOutputs) {
        if (cancelRequested()) {
          return ok;
        }

        if (shouldSkipTemplateOutput(entry, outputPath)) {
          kLog.debug("skipping template {} -> {} (client not installed)", entry.name, outputPath);
          continue;
        }

        if (effectiveInput.empty()) {
          kLog.warn("failed to resolve input path for template {} -> {}; skipping", entry.name, outputPath);
          outputsOk = false;
          ok = false;
          continue;
        }

        const auto fileResult =
            EngineImpl(m_themeData, renderOptions).renderFile(effectiveInput, std::filesystem::path(outputPath));
        if (!fileResult.success) {
          outputsOk = false;
          ok = false;
          continue;
        }
        anyWrote = anyWrote || fileResult.wrote;
      }

      if (cancelRequested()) {
        return ok;
      }

      if (hasOutputs && outputsOk && !anyWrote && renderOptions.skipHooksWhenUnchanged) {
        kLog.debug("template {} unchanged; skipping post hook", entry.name);
        continue;
      }

      if ((hasOutputs && outputsOk) || (!hasOutputs && (!entry.postHook.empty() || !entry.postAction.empty()))) {
        if (!runPostAction()) {
          ok = false;
        }
        // An inline post_hook is a barrier: it must not overlap with a background hook
        // started earlier in this run.
        if (!entry.hookAsync && !entry.postHook.empty() && renderOptions.hookRunner != nullptr) {
          renderOptions.hookRunner->waitIdle();
        }
        runHook(entry.postHook, /*async=*/entry.hookAsync);
      }
    }

    return ok;
  }

} // namespace noctalia::theme
