// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License, Version 2.0.
#include "shell/app/icon_manager.h"

#include <gtk/gtk.h>
#include <algorithm>
#include <cmath>

#include "shell/common/linux_desktop.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColorPriv.h"
#include "ui/gfx/image/image_skia.h"

namespace lynxtron {
gfx::Image LoadPlatformIcon(const base::FilePath& path,
                            IconManager::IconSize size,
                            float scale_factor) {
  if (!EnsureLinuxDesktop()) return {};
  auto* file = g_file_new_for_path(path.value().c_str());
  auto* info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_ICON,
                                G_FILE_QUERY_INFO_NONE, nullptr, nullptr);
  g_object_unref(file);
  if (!info) return {};
  auto* gicon = g_file_info_get_icon(info);
  auto* display = gdk_display_get_default();
  auto* icon = (gicon && display)
                   ? gtk_icon_theme_lookup_by_gicon(
                         gtk_icon_theme_get_for_display(display), gicon,
                         IconManager::GetPixelSize(size),
                         std::max(1, static_cast<int>(std::ceil(scale_factor))),
                         GTK_TEXT_DIR_NONE, GTK_ICON_LOOKUP_PRELOAD)
                   : nullptr;
  g_object_unref(info);
  if (!icon) return {};
  auto* icon_file = gtk_icon_paintable_get_file(icon);
  auto* stream = icon_file ? g_file_read(icon_file, nullptr, nullptr) : nullptr;
  if (icon_file) g_object_unref(icon_file);
  const int pixels_size = std::max(
      1, static_cast<int>(std::ceil(IconManager::GetPixelSize(size) * scale_factor)));
  auto* pixbuf = stream ? gdk_pixbuf_new_from_stream_at_scale(
      G_INPUT_STREAM(stream), pixels_size, pixels_size, TRUE, nullptr, nullptr)
                       : nullptr;
  if (stream) g_object_unref(stream);
  g_object_unref(icon);
  if (!pixbuf) return {};
  const int width = gdk_pixbuf_get_width(pixbuf);
  const int height = gdk_pixbuf_get_height(pixbuf);
  const int stride = gdk_pixbuf_get_rowstride(pixbuf);
  const int channels = gdk_pixbuf_get_n_channels(pixbuf);
  const int bps = gdk_pixbuf_get_bits_per_sample(pixbuf);
  if (width <= 0 || height <= 0 || channels < 1 || bps != 8) {
    g_object_unref(pixbuf);
    return {};
  }
  SkBitmap bitmap;
  if (!bitmap.tryAllocN32Pixels(width, height)) {
    g_object_unref(pixbuf);
    return {};
  }
  auto* pixels = gdk_pixbuf_get_pixels(pixbuf);
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      auto* pixel = pixels + y * stride + x * channels;
      const uint8_t r = pixel[0];
      const uint8_t g = channels >= 3 ? pixel[1] : pixel[0];
      const uint8_t b = channels >= 3 ? pixel[2] : pixel[0];
      const uint8_t a =
          channels == 4 ? pixel[3] : (channels == 2 ? pixel[1] : 255);
      *bitmap.getAddr32(x, y) = SkPreMultiplyARGB(a, r, g, b);
    }
  }
  g_object_unref(pixbuf);
  return gfx::Image(gfx::ImageSkia::CreateFromBitmap(bitmap, scale_factor));
}
}  // namespace lynxtron
