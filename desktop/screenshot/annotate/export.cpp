#include "screenshot/annotate/export.h"

#include "screenshot/annotate/paint.h"

#include <algorithm>
#include <cmath>

namespace screenshot::annotate {
  namespace {

    void argb32ToStraightRgba(const unsigned char* src, int srcStride, std::uint8_t* dst, int width, int height) {
      for (int y = 0; y < height; ++y) {
        const auto* row = reinterpret_cast<const std::uint32_t*>(
            src + (static_cast<std::size_t>(y) * static_cast<std::size_t>(srcStride))
        );
        std::uint8_t* outRow = dst + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4U);
        for (int x = 0; x < width; ++x) {
          const std::uint32_t pixel = row[static_cast<std::size_t>(x)];
          const auto a = static_cast<std::uint8_t>((pixel >> 24) & 0xFFU);
          auto r = static_cast<std::uint8_t>((pixel >> 16) & 0xFFU);
          auto g = static_cast<std::uint8_t>((pixel >> 8) & 0xFFU);
          auto b = static_cast<std::uint8_t>(pixel & 0xFFU);
          if (a != 0 && a != 255) {
            r = static_cast<std::uint8_t>(std::min(255, ((r * 255) + (a / 2)) / a));
            g = static_cast<std::uint8_t>(std::min(255, ((g * 255) + (a / 2)) / a));
            b = static_cast<std::uint8_t>(std::min(255, ((b * 255) + (a / 2)) / a));
          }
          outRow[(x * 4) + 0] = r;
          outRow[(x * 4) + 1] = g;
          outRow[(x * 4) + 2] = b;
          outRow[(x * 4) + 3] = a;
        }
      }
    }
  } // namespace

  cairo_surface_t* toCairoSurface(const RgbaImage& image) {
    if (image.width <= 0 || image.height <= 0) {
      return nullptr;
    }
    const auto expected = static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4U;
    if (image.rgba.size() < expected) {
      return nullptr;
    }

    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, image.width, image.height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
      cairo_surface_destroy(surface);
      return nullptr;
    }

    unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    for (int y = 0; y < image.height; ++y) {
      auto* dstRow =
          reinterpret_cast<std::uint32_t*>(data + (static_cast<std::size_t>(y) * static_cast<std::size_t>(stride)));
      const std::uint8_t* srcRow =
          image.rgba.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) * 4U);
      for (int x = 0; x < image.width; ++x) {
        const std::uint32_t r = srcRow[(x * 4) + 0];
        const std::uint32_t g = srcRow[(x * 4) + 1];
        const std::uint32_t b = srcRow[(x * 4) + 2];
        const std::uint32_t a = srcRow[(x * 4) + 3];
        // cairo ARGB32 is premultiplied.
        const std::uint32_t pr = ((r * a) + 127) / 255;
        const std::uint32_t pg = ((g * a) + 127) / 255;
        const std::uint32_t pb = ((b * a) + 127) / 255;
        dstRow[static_cast<std::size_t>(x)] = (a << 24) | (pr << 16) | (pg << 8) | pb;
      }
    }
    cairo_surface_mark_dirty(surface);
    return surface;
  }

  void
  copyArgb32RectToRgba(cairo_surface_t* source, int x, int y, int width, int height, std::vector<std::uint8_t>& out) {
    out.clear();
    if (source == nullptr || width <= 0 || height <= 0) {
      return;
    }
    cairo_surface_flush(source);
    const unsigned char* data = cairo_image_surface_get_data(source);
    const int stride = cairo_image_surface_get_stride(source);
    const int surfaceWidth = cairo_image_surface_get_width(source);
    const int surfaceHeight = cairo_image_surface_get_height(source);
    if (data == nullptr || x < 0 || y < 0 || x + width > surfaceWidth || y + height > surfaceHeight) {
      return;
    }

    out.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4U);
    argb32ToStraightRgba(
        data + (static_cast<std::size_t>(y) * static_cast<std::size_t>(stride)) + (static_cast<std::size_t>(x) * 4U),
        stride, out.data(), width, height
    );
  }

  RgbaImage
  composeExport(const RgbaImage& background, double logicalWidth, double logicalHeight, const Document& document) {
    // Blur samples the untouched capture, so the annotated canvas is a separate surface.
    cairo_surface_t* source = toCairoSurface(background);
    if (source == nullptr) {
      return RgbaImage{};
    }
    cairo_surface_t* canvas = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, background.width, background.height);
    if (cairo_surface_status(canvas) != CAIRO_STATUS_SUCCESS) {
      cairo_surface_destroy(canvas);
      cairo_surface_destroy(source);
      return RgbaImage{};
    }

    const double scaleX = logicalWidth > 0.0 ? static_cast<double>(background.width) / logicalWidth : 1.0;
    const double scaleY = logicalHeight > 0.0 ? static_cast<double>(background.height) / logicalHeight : 1.0;

    cairo_t* cr = cairo_create(canvas);
    cairo_set_source_surface(cr, source, 0.0, 0.0);
    cairo_paint(cr);
    cairo_scale(cr, scaleX, scaleY);
    renderAnnotations(cr, document.annotations(), source, std::min(scaleX, scaleY));
    cairo_destroy(cr);

    cairo_surface_t* result = canvas;
    if (const auto crop = document.crop(); crop.has_value() && crop->width > 0.0 && crop->height > 0.0) {
      const int cropX = std::clamp(static_cast<int>(std::round(crop->x * scaleX)), 0, background.width - 1);
      const int cropY = std::clamp(static_cast<int>(std::round(crop->y * scaleY)), 0, background.height - 1);
      const int cropWidth = std::clamp(static_cast<int>(std::round(crop->width * scaleX)), 1, background.width - cropX);
      const int cropHeight =
          std::clamp(static_cast<int>(std::round(crop->height * scaleY)), 1, background.height - cropY);

      cairo_surface_t* cropped = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cropWidth, cropHeight);
      if (cairo_surface_status(cropped) == CAIRO_STATUS_SUCCESS) {
        cairo_t* cropCr = cairo_create(cropped);
        cairo_set_source_surface(cropCr, canvas, -static_cast<double>(cropX), -static_cast<double>(cropY));
        cairo_paint(cropCr);
        cairo_destroy(cropCr);
        result = cropped;
      } else {
        cairo_surface_destroy(cropped);
      }
    }

    cairo_surface_flush(result);
    const int outWidth = cairo_image_surface_get_width(result);
    const int outHeight = cairo_image_surface_get_height(result);
    RgbaImage out{
        .width = outWidth,
        .height = outHeight,
        .rgba = {},
    };
    out.rgba.resize(static_cast<std::size_t>(outWidth) * static_cast<std::size_t>(outHeight) * 4U);
    argb32ToStraightRgba(
        cairo_image_surface_get_data(result), cairo_image_surface_get_stride(result), out.rgba.data(), outWidth,
        outHeight
    );

    if (result != canvas) {
      cairo_surface_destroy(result);
    }
    cairo_surface_destroy(canvas);
    cairo_surface_destroy(source);
    return out;
  }
} // namespace screenshot::annotate
