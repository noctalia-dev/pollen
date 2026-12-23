#pragma once

#include "shell/bar/widget.h"
#include "system/format_units.h"
#include "ui/palette.h"

#include <string>

enum class SysmonStat {
  CpuUsage,
  CpuTemp,
  CpuFreq,
  GpuTemp,
  GpuUsage,
  GpuVram,
  GpuVramUsed,
  RamUsed,
  RamPct,
  SwapPct,
  DiskUsedPct,
  DiskUsed,
  DiskFreePct,
  DiskFree,
  NetRx,
  NetTx
};
enum class SysmonVisualization { Graph, Gauge, None };

struct SysmonWidgetOptions {
  SysmonStat stat = SysmonStat::CpuUsage;
  std::string diskPath = "/";
  std::string glyph;
  std::string customImage;
  std::string customLabel;
  bool customImageColorize = false;
  std::string networkInterface;
  FormatUnits::DecimalByteRateUnit networkSpeedUnit = FormatUnits::DecimalByteRateUnit::Auto;
  bool networkSpeedCompact = false;
  int networkSpeedDecimalPlaces = 1;
  SysmonVisualization visualization = SysmonVisualization::Gauge;
  bool showCpuCores = false;
  ColorSpec highlightColor = colorSpecFromRole(ColorRole::Error);
  bool showGlyph = true;
  bool showValue = true;
  int labelMinWidth = 0;
  bool showUnits = true;
  GlyphPosition glyphPosition = GlyphPosition::Before;
  bool peek = false;
  int peekDelayMs = kBarRevealDelayMs;

  // One gauge per core instead of a single one.
  bool splitsCores() const noexcept {
    return showCpuCores && stat == SysmonStat::CpuUsage && visualization == SysmonVisualization::Gauge;
  }
};
