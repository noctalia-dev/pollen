#pragma once

// Every List view column, in default display order. A row generates the column's enumerators, labels, settings, sort
// action and menu entries; entry_details.cpp supplies its value. Media columns come last, starting at Dimensions.
//   X(Kind, field, config name, label key, glyph, default width, shown by default)
// clang-format off
#define LUCIOLE_DETAILS_COLUMNS(X) \
  X(Type, type, "type", "common.type", "category", 152, true) \
  X(Size, size, "size", "common.size", "scale", 118, true) \
  X(Modified, modified, "modified", "common.modified", "pencil", 156, true) \
  X(Accessed, accessed, "accessed", "common.accessed", "eye", 156, false) \
  X(Created, created, "created", "common.created", "calendar-plus", 156, false) \
  X(Owner, owner, "owner", "common.owner", "user", 128, false) \
  X(Group, group, "group", "common.group", "users", 128, false) \
  X(Permissions, permissions, "permissions", "common.permissions", "lock", 112, false) \
  X(Location, location, "location", "common.location", "map-pin", 260, false) \
  X(Items, items, "items", "common.items", "files", 96, false) \
  X(Dimensions, dimensions, "dimensions", "common.dimensions", "dimensions", 128, false) \
  X(Duration, duration, "duration", "common.duration", "clock", 112, false) \
  X(BitRate, bitRate, "bit_rate", "common.bit-rate", "wave-sine", 112, false) \
  X(AudioCodec, audioCodec, "audio_codec", "common.audio-codec", "music", 120, false) \
  X(VideoCodec, videoCodec, "video_codec", "common.video-codec", "movie", 120, false) \
  X(DatePhotographed, datePhotographed, "date_photographed", "common.date-photographed", "camera", 156, false) \
  X(Width, width, "width", "common.width", "arrows-horizontal", 96, false) \
  X(Height, height, "height", "common.height", "arrows-vertical", 96, false) \
  X(Orientation, orientation, "orientation", "common.orientation", "rotate", 152, false) \
  X(Album, album, "album", "common.album", "disc", 148, false) \
  X(Artist, artist, "artist", "common.artist", "microphone", 132, false) \
  X(Genre, genre, "genre", "common.genre", "tag", 120, false) \
  X(ReleaseYear, releaseYear, "release_year", "common.release-year", "calendar-event", 96, false) \
  X(Track, track, "track", "common.track", "list-numbers", 80, false) \
  X(AspectRatio, aspectRatio, "aspect_ratio", "common.aspect-ratio", "crop", 104, false) \
  X(ColorSpace, colorSpace, "color_space", "common.color-space", "palette", 112, false) \
  X(FrameRate, frameRate, "frame_rate", "common.frame-rate", "video", 104, false) \
  X(PixelFormat, pixelFormat, "pixel_format", "common.pixel-format", "grid-dots", 120, false)
// clang-format on
