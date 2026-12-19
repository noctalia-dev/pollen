#include "theme/custom/palette_extractor.h"

#include "theme/color.h"
#include "theme/material/color_utils.h"
#include "theme/material/hct.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace noctalia::theme::custom {

  namespace {

    // ────────────────────────────────────────────────────────────────────────────
    // HCT lookup
    // ────────────────────────────────────────────────────────────────────────────

    struct Hct {
      double hue, chroma, tone;
    };

    Hct colorToHct(const Color& c) {
      const material::Hct h(c.toArgb());
      return {h.hue(), h.chroma(), h.tone()};
    }

    // ────────────────────────────────────────────────────────────────────────────
    // Downsample + k-means in Lab space
    // ────────────────────────────────────────────────────────────────────────────

    std::vector<Color> downsamplePixels(const std::vector<uint8_t>& rgb, int factor = 4) {
      std::vector<Color> out;
      const int step = factor * factor;
      const size_t npix = rgb.size() / 3;
      out.reserve(npix / static_cast<size_t>(step) + 1);
      for (size_t i = 0; i < npix; i += static_cast<size_t>(step)) {
        out.emplace_back(rgb[i * 3 + 0], rgb[i * 3 + 1], rgb[i * 3 + 2]);
      }
      return out;
    }

    struct Cluster {
      Color centroid;       // averaged (Lab → RGB)
      Color representative; // actual input pixel closest to centroid
      int count;
    };

    // Lab-space k-means with deterministic init (indices sorted by L, even
    // stride). 10 iterations by default. Returns clusters sorted by size desc,
    // each with its averaged centroid, the closest input pixel (representative),
    // and the cluster count.
    std::vector<Cluster> kmeansCluster(const std::vector<Color>& colors, int k, int iterations = 10) {
      const int n = static_cast<int>(colors.size());
      if (n < k) {
        std::vector<Cluster> out;
        std::unordered_map<uint32_t, int> counts;
        for (const auto& c : colors) {
          counts[c.toArgb()]++;
        }
        for (const auto& kv : counts) {
          const Color c = Color::fromArgb(kv.first);
          out.push_back({c, c, kv.second});
          if (static_cast<int>(out.size()) >= k) {
            break;
          }
        }
        return out;
      }

      std::vector<material::Lab> labs(static_cast<size_t>(n));
      for (int i = 0; i < n; ++i) {
        labs[static_cast<size_t>(i)] = material::labFromArgb(colors[static_cast<size_t>(i)].toArgb());
      }

      // Deterministic init: sort indices by L, pick evenly spaced.
      std::vector<int> sortedIdx(static_cast<size_t>(n));
      for (int i = 0; i < n; ++i) {
        sortedIdx[static_cast<size_t>(i)] = i;
      }
      // Stable sort so tied L values preserve their original order.
      std::ranges::stable_sort(sortedIdx, [&](int a, int b) {
        return labs[static_cast<size_t>(a)].l < labs[static_cast<size_t>(b)].l;
      });

      std::vector<material::Lab> centroids(static_cast<size_t>(k));
      const int step = n / k;
      for (int i = 0; i < k; ++i) {
        centroids[static_cast<size_t>(i)] = labs[static_cast<size_t>(sortedIdx[static_cast<size_t>(i * step)])];
      }

      std::vector<int> assignments(static_cast<size_t>(n), 0);
      for (int iter = 0; iter < iterations; ++iter) {
        // Assign each color to the nearest centroid.
        for (int idx = 0; idx < n; ++idx) {
          double minDist = std::numeric_limits<double>::infinity();
          int minCluster = 0;
          for (int ci = 0; ci < k; ++ci) {
            const double d = labs[static_cast<size_t>(idx)].deltaE(centroids[static_cast<size_t>(ci)]);
            if (d < minDist) {
              minDist = d;
              minCluster = ci;
            }
          }
          assignments[static_cast<size_t>(idx)] = minCluster;
        }

        // Recompute centroids as mean of assigned Lab points.
        std::vector<material::Lab> acc(static_cast<size_t>(k), {0.0, 0.0, 0.0});
        std::vector<int> cnt(static_cast<size_t>(k), 0);
        for (int idx = 0; idx < n; ++idx) {
          const int ci = assignments[static_cast<size_t>(idx)];
          acc[static_cast<size_t>(ci)].l += labs[static_cast<size_t>(idx)].l;
          acc[static_cast<size_t>(ci)].a += labs[static_cast<size_t>(idx)].a;
          acc[static_cast<size_t>(ci)].b += labs[static_cast<size_t>(idx)].b;
          cnt[static_cast<size_t>(ci)]++;
        }
        for (int ci = 0; ci < k; ++ci) {
          if (cnt[static_cast<size_t>(ci)] > 0) {
            const auto nd = static_cast<double>(cnt[static_cast<size_t>(ci)]);
            centroids[static_cast<size_t>(ci)] = {
                acc[static_cast<size_t>(ci)].l / nd, acc[static_cast<size_t>(ci)].a / nd,
                acc[static_cast<size_t>(ci)].b / nd
            };
          }
        }
      }

      // Final pass: count + find representative pixel (closest to centroid).
      std::vector<int> clusterCounts(static_cast<size_t>(k), 0);
      std::vector<std::pair<Color, double>> reps(
          static_cast<size_t>(k), {Color(0, 0, 0), std::numeric_limits<double>::infinity()}
      );
      for (int idx = 0; idx < n; ++idx) {
        const int ci = assignments[static_cast<size_t>(idx)];
        clusterCounts[static_cast<size_t>(ci)]++;
        const double d = labs[static_cast<size_t>(idx)].deltaE(centroids[static_cast<size_t>(ci)]);
        if (d < reps[static_cast<size_t>(ci)].second) {
          reps[static_cast<size_t>(ci)] = {colors[static_cast<size_t>(idx)], d};
        }
      }

      std::vector<Cluster> results;
      for (int ci = 0; ci < k; ++ci) {
        if (clusterCounts[static_cast<size_t>(ci)] > 0) {
          results.push_back(
              {Color::fromArgb(material::argbFromLab(centroids[static_cast<size_t>(ci)])),
               reps[static_cast<size_t>(ci)].first, clusterCounts[static_cast<size_t>(ci)]}
          );
        }
      }
      std::ranges::stable_sort(results, std::ranges::greater{}, &Cluster::count);
      return results;
    }

    // ────────────────────────────────────────────────────────────────────────────
    // Hue families: 6 non-uniform buckets used by the scoring functions.
    // ────────────────────────────────────────────────────────────────────────────

    int hueToFamily(double hue) {
      if (hue >= 330.0 || hue < 30.0) {
        return 0; // RED
      }
      if (hue < 60.0) {
        return 1; // ORANGE
      }
      if (hue < 105.0) {
        return 2; // YELLOW
      }
      if (hue < 190.0) {
        return 3; // GREEN
      }
      if (hue < 270.0) {
        return 4; // BLUE
      }
      return 5; // PURPLE
    }

    double familyCenterHue(int family) {
      static const double centers[6] = {0.0, 45.0, 82.5, 147.5, 230.0, 300.0};
      return centers[family];
    }

    double circularHueDiff(double h1, double h2) {
      const double diff = std::fabs(h1 - h2);
      return std::min(diff, 360.0 - diff);
    }

    // ────────────────────────────────────────────────────────────────────────────
    // Scheme-specific scoring over quantized clusters.
    // ────────────────────────────────────────────────────────────────────────────

    struct Scored {
      Color color;
      double score;
    };

    // Vibrant: count^0.3 weighting, chroma-prioritized with tone/hue penalties.
    std::vector<Scored> scoreChroma(const std::vector<std::pair<Color, int>>& in) {
      std::vector<Scored> out;
      out.reserve(in.size());
      for (const auto& [color, count] : in) {
        const auto hct = colorToHct(color);
        const double chromaScore = hct.chroma;
        double tonePenalty = 0.0;
        if (hct.tone < 20.0) {
          tonePenalty = (20.0 - hct.tone) * 2.0;
        } else if (hct.tone > 80.0) {
          tonePenalty = (hct.tone - 80.0) * 1.5;
        } else if (hct.tone < 40.0) {
          tonePenalty = (40.0 - hct.tone) * 0.5;
        } else if (hct.tone > 60.0) {
          tonePenalty = (hct.tone - 60.0) * 0.3;
        }
        double huePenalty = 0.0;
        if (hct.hue > 80.0 && hct.hue < 110.0) {
          huePenalty = 5.0;
        }
        const double score = (chromaScore - tonePenalty - huePenalty) * std::pow(static_cast<double>(count), 0.3);
        out.push_back({color, score});
      }
      std::ranges::stable_sort(out, std::ranges::greater{}, &Scored::score);
      return out;
    }

    // Faithful: count-by-hue-family scoring.
    std::vector<Scored> scoreCount(const std::vector<std::pair<Color, int>>& in) {
      constexpr double MIN_CHROMA = 10.0;
      struct Entry {
        Color color;
        double hue;
        double chroma;
        int count;
      };
      std::unordered_map<int, std::vector<Entry>> families;

      for (const auto& [color, count] : in) {
        const auto hct = colorToHct(color);
        if (hct.chroma >= MIN_CHROMA) {
          families[hueToFamily(hct.hue)].push_back({color, hct.hue, hct.chroma, count});
        }
      }

      if (families.empty()) {
        std::vector<Scored> result;
        result.reserve(in.size());
        for (const auto& [color, count] : in) {
          result.push_back({color, static_cast<double>(count)});
        }
        std::ranges::stable_sort(result, std::ranges::greater{}, &Scored::score);
        return result;
      }

      std::vector<std::pair<int, int>> familyTotals;
      for (auto& [fam, entries] : families) {
        int tot = 0;
        for (const auto& e : entries) {
          tot += e.count;
        }
        familyTotals.emplace_back(fam, tot);
      }
      std::ranges::stable_sort(familyTotals, std::ranges::greater{}, [](const auto& entry) { return entry.second; });

      std::vector<Scored> result;
      for (size_t rank = 0; rank < familyTotals.size(); ++rank) {
        const int fam = familyTotals[rank].first;
        auto& entries = families[fam];
        std::ranges::stable_sort(entries, [](const Entry& a, const Entry& b) {
          if (a.count != b.count) {
            return a.count > b.count;
          }
          return a.chroma > b.chroma;
        });
        for (const auto& e : entries) {
          const double score = static_cast<double>(familyTotals.size() - rank) * 1'000'000.0
              + static_cast<double>(e.count) * 1000.0
              + e.chroma;
          result.push_back({e.color, score});
        }
      }
      std::ranges::stable_sort(result, std::ranges::greater{}, &Scored::score);
      return result;
    }

    // Dysfunctional: prefer the 2nd most dominant hue family.
    std::vector<Scored> scoreDysfunctional(const std::vector<std::pair<Color, int>>& in) {
      constexpr double MIN_CHROMA = 10.0;
      constexpr double MIN_HUE_DISTANCE = 45.0;
      constexpr double MIN_COUNT_RATIO = 0.02;

      struct Entry {
        Color color;
        double hue;
        double chroma;
        int count;
      };
      std::unordered_map<int, std::vector<Entry>> families;

      for (const auto& [color, count] : in) {
        const auto hct = colorToHct(color);
        if (hct.chroma >= MIN_CHROMA) {
          families[hueToFamily(hct.hue)].push_back({color, hct.hue, hct.chroma, count});
        }
      }

      if (families.empty()) {
        std::vector<Scored> result;
        result.reserve(in.size());
        for (const auto& [color, count] : in) {
          result.push_back({color, static_cast<double>(count)});
        }
        std::ranges::stable_sort(result, std::ranges::greater{}, &Scored::score);
        return result;
      }

      std::vector<std::pair<int, int>> familyTotals;
      for (auto& [fam, entries] : families) {
        int tot = 0;
        for (const auto& e : entries) {
          tot += e.count;
        }
        familyTotals.emplace_back(fam, tot);
      }
      std::ranges::stable_sort(familyTotals, std::ranges::greater{}, [](const auto& entry) { return entry.second; });

      const int dominantFamily = familyTotals[0].first;
      const double dominantCenter = familyCenterHue(dominantFamily);
      int totalColorful = 0;
      for (const auto& [f, c] : familyTotals) {
        totalColorful += c;
      }
      const double minCount = static_cast<double>(totalColorful) * MIN_COUNT_RATIO;

      struct Distant {
        int family;
        int count;
        double hueDiff;
        double maxChroma;
      };
      std::vector<Distant> distant;
      std::vector<int> close = {dominantFamily};
      for (size_t i = 1; i < familyTotals.size(); ++i) {
        const int fam = familyTotals[i].first;
        const int cnt = familyTotals[i].second;
        const double famCenter = familyCenterHue(fam);
        const double hueDiff = circularHueDiff(dominantCenter, famCenter);
        if (hueDiff >= MIN_HUE_DISTANCE && static_cast<double>(cnt) >= minCount) {
          double maxChroma = 0.0;
          for (const auto& e : families[fam]) {
            maxChroma = std::max(maxChroma, e.chroma);
          }
          distant.push_back({fam, cnt, hueDiff, maxChroma});
        } else {
          close.push_back(fam);
        }
      }

      std::ranges::stable_sort(distant, [](const Distant& a, const Distant& b) {
        return a.hueDiff * a.maxChroma > b.hueDiff * b.maxChroma;
      });

      std::vector<Scored> result;
      for (size_t rank = 0; rank < distant.size(); ++rank) {
        const int fam = distant[rank].family;
        auto& entries = families[fam];
        std::ranges::stable_sort(entries, [](const Entry& a, const Entry& b) {
          if (a.chroma != b.chroma) {
            return a.chroma > b.chroma;
          }
          return a.count > b.count;
        });
        for (const auto& e : entries) {
          const double score = static_cast<double>(distant.size() - rank) * 1'000'000.0
              + e.chroma * 1000.0
              + static_cast<double>(e.count);
          result.push_back({e.color, score});
        }
      }
      for (int fam : close) {
        auto& entries = families[fam];
        std::ranges::stable_sort(entries, [](const Entry& a, const Entry& b) {
          if (a.count != b.count) {
            return a.count > b.count;
          }
          return a.chroma > b.chroma;
        });
        for (const auto& e : entries) {
          const double score = static_cast<double>(e.count) * 1000.0 + e.chroma;
          result.push_back({e.color, score});
        }
      }
      std::ranges::stable_sort(result, std::ranges::greater{}, &Scored::score);
      return result;
    }

    // Muted: pure count, no chroma filter.
    std::vector<Scored> scoreMuted(const std::vector<std::pair<Color, int>>& in) {
      std::vector<Scored> out;
      out.reserve(in.size());
      for (const auto& [color, count] : in) {
        out.push_back({color, static_cast<double>(count)});
      }
      std::ranges::stable_sort(out, std::ranges::greater{}, &Scored::score);
      return out;
    }

    // ────────────────────────────────────────────────────────────────────────────
    // Palette extraction: downsample → cluster → score → pick top k seeds.
    // ────────────────────────────────────────────────────────────────────────────

    std::vector<Color> extractPaletteImpl(const std::vector<uint8_t>& rgb112, Scheme scheme, int k) {
      auto sampled = downsamplePixels(rgb112, 4);

      int clusterCount = 20;
      std::vector<Color> filtered = sampled;

      if (scheme == Scheme::Vibrant) {
        clusterCount = 20;
        // Pre-filter to chroma >= 5.0 in Cam16; fall back to sampled if too sparse.
        std::vector<Color> kept;
        for (const auto& c : sampled) {
          const auto hct = colorToHct(c);
          if (hct.chroma >= 5.0) {
            kept.push_back(c);
          }
        }
        filtered = (static_cast<int>(kept.size()) >= clusterCount * 2) ? kept : sampled;
      } else if (scheme == Scheme::Faithful || scheme == Scheme::Soft || scheme == Scheme::Dysfunctional) {
        clusterCount = 48;
      } else if (scheme == Scheme::Muted) {
        clusterCount = 24;
      }

      auto clusters = kmeansCluster(filtered, clusterCount);

      // Vibrant is scored from averaged centroids for smoother output; the
      // other schemes score from representative pixels (actual image colours).
      std::vector<std::pair<Color, int>> scoringInput;
      scoringInput.reserve(clusters.size());
      if (scheme == Scheme::Vibrant) {
        for (const auto& c : clusters) {
          scoringInput.emplace_back(c.centroid, c.count);
        }
      } else {
        for (const auto& c : clusters) {
          scoringInput.emplace_back(c.representative, c.count);
        }
      }

      std::vector<Scored> scored;
      switch (scheme) {
      case Scheme::Vibrant:
        scored = scoreChroma(scoringInput);
        break;
      case Scheme::Faithful:
      case Scheme::Soft:
        scored = scoreCount(scoringInput);
        break;
      case Scheme::Dysfunctional:
        scored = scoreDysfunctional(scoringInput);
        break;
      case Scheme::Muted:
      default:
        scored = scoreMuted(scoringInput);
        break;
      }

      std::vector<Color> finalColors;
      finalColors.reserve(scored.size());
      for (const auto& s : scored) {
        finalColors.push_back(s.color);
      }

      // If scoring returned fewer than k colours, synthesise the rest by
      // rotating the primary in 60° steps.
      while (static_cast<int>(finalColors.size()) < k) {
        if (finalColors.empty()) {
          finalColors.push_back(Color::fromHex("#6750A4"));
          continue;
        }
        const Color base = finalColors.front();
        const double offset = static_cast<double>(finalColors.size()) * 60.0;
        finalColors.push_back(shiftHue(base, offset));
      }

      finalColors.resize(static_cast<size_t>(k));
      return finalColors;
    }
  } // namespace

  std::vector<Color> extractPalette(const std::vector<uint8_t>& rgb112, Scheme scheme, int k) {
    return extractPaletteImpl(rgb112, scheme, k);
  }

} // namespace noctalia::theme::custom
