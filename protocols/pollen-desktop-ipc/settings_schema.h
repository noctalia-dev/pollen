#pragma once

// The part of config-dump that describes every config key: an object of rows by dotted path.
namespace pollen::desktop::ipc::settings_schema {
  inline constexpr char root[] = "settings_schema";
  inline constexpr char defaultValue[] = "default"; // Absent for a key that may stay unset.
  inline constexpr char min[] = "min";              // Absent when unlimited.
  inline constexpr char max[] = "max";
  inline constexpr char percentMax[] = "percent_max"; // For a length: min and max are pixels.
  inline constexpr char values[] = "values";
} // namespace pollen::desktop::ipc::settings_schema
