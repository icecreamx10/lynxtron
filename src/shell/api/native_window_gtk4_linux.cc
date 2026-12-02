// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License Version 2.0 that can be found in the
// LICENSE file in the root directory of this source tree.

#include <gtk/gtk.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/logging.h"
#include "shell/api/api_native_image.h"
#include "shell/app/application.h"
#include "shell/app/native_window.h"
#include "shell/common/gin_helper/dictionary.h"
#include "shell/common/linux_desktop.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/display/screen.h"
#include "ui/gfx/image/image.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <gdk/x11/gdkx.h>

namespace lynxtron {

namespace {

std::atomic<uint64_t> g_next_window_css_id{1};

class NativeWindowLinux : public NativeWindow {
 public:
  NativeWindowLinux(const gin_helper::Dictionary& options, NativeWindow* parent)
      : NativeWindow(options, parent),
        normal_bounds_(0, 0, width(), height()),
        bounds_(0, 0, width(), height()),
        css_class_("lynxtron-win-" +
                   std::to_string(
                       g_next_window_css_id.fetch_add(1, std::memory_order_relaxed))) {
    CHECK(EnsureLinuxDesktop())
        << "Cannot open Linux display; use windowless mode without DISPLAY.";
    auto_hide_menu_bar_ = options.ValueOrDefault("autoHideMenuBar", false);
    menu_bar_visible_ = !auto_hide_menu_bar_;
    widget_ = gtk_window_new();
    gtk_widget_add_css_class(widget_, css_class_.c_str());
    auto* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(widget_), content);
    g_object_set_data(G_OBJECT(widget_), "lynxtron-content", content);
    ApplyLinuxApplicationMenu(this);
    UpdateMenuBarVisibility();
    ApplyBackgroundColor();
    gtk_window_set_default_size(GTK_WINDOW(widget_), width(), height());
    gtk_window_set_decorated(GTK_WINDOW(widget_), frame());
    gtk_window_set_resizable(GTK_WINDOW(widget_), resizable());
    gtk_window_set_modal(GTK_WINDOW(widget_), is_modal());
    SetParentWindow(parent);
    // Support Alt-key menu bar toggle when autoHideMenuBar is enabled.
    menu_key_controller_ = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(menu_key_controller_,
                                               GTK_PHASE_CAPTURE);
    g_signal_connect(
        menu_key_controller_, "key-pressed",
        G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint,
                       GdkModifierType state, gpointer data) -> gboolean {
          auto* self = static_cast<NativeWindowLinux*>(data);
          if (!self->auto_hide_menu_bar_) return FALSE;
          if (keyval == GDK_KEY_Alt_L || keyval == GDK_KEY_Alt_R) {
            const GdkModifierType other = static_cast<GdkModifierType>(
                state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_SUPER_MASK));
            self->alt_tap_armed_ = (other == 0);
          } else {
            self->alt_tap_armed_ = false;
            if (keyval == GDK_KEY_Escape && self->menu_bar_visible_) {
              self->menu_bar_visible_ = false;
              self->UpdateMenuBarVisibility();
            }
          }
          return FALSE;
        }),
        this);
    g_signal_connect(
        menu_key_controller_, "key-released",
        G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint,
                       GdkModifierType, gpointer data) {
          auto* self = static_cast<NativeWindowLinux*>(data);
          if (!self->auto_hide_menu_bar_ || !self->alt_tap_armed_) return;
          if (keyval == GDK_KEY_Alt_L || keyval == GDK_KEY_Alt_R) {
            self->alt_tap_armed_ = false;
            self->menu_bar_visible_ = !self->menu_bar_visible_;
            self->UpdateMenuBarVisibility();
          }
        }),
        this);
    gtk_widget_add_controller(widget_, menu_key_controller_);
    g_signal_connect(widget_, "close-request",
                     G_CALLBACK(+[](GtkWindow*, gpointer data) -> gboolean {
                       auto* self = static_cast<NativeWindowLinux*>(data);
                       if (self->closable())
                         self->NotifyWindowCloseButtonClicked();
                       return TRUE;
                     }),
                     this);
    g_signal_connect(widget_, "notify::is-active",
                     G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
                       auto* self = static_cast<NativeWindowLinux*>(data);
                       if (self->IsFocused())
                         self->NotifyWindowFocus();
                       else
                         self->NotifyWindowBlur();
                     }),
                     this);
    g_signal_connect(
        widget_, "realize", G_CALLBACK(+[](GtkWidget*, gpointer data) {
          auto* self = static_cast<NativeWindowLinux*>(data);
          self->surface_ = gtk_native_get_surface(GTK_NATIVE(self->widget_));
          g_signal_connect(
              self->surface_, "notify::state",
              G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
                static_cast<NativeWindowLinux*>(data)->UpdateState();
              }),
              data);
          for (const char* signal : {"notify::width", "notify::height"})
            g_signal_connect(
                self->surface_, signal,
                G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
                  static_cast<NativeWindowLinux*>(data)->UpdateSize();
                }),
                data);
          if (auto* clock = gdk_surface_get_frame_clock(self->surface_)) {
            self->frame_clock_ = GDK_FRAME_CLOCK(g_object_ref(clock));
            g_signal_connect_after(
                self->frame_clock_, "layout",
                G_CALLBACK(+[](GdkFrameClock*, gpointer data) {
                  auto* win = static_cast<NativeWindowLinux*>(data);
                  win->UpdateSize();
                  if (win->GetSizeConstraints().HasMaximumSize()) {
                    win->ApplyX11SizeHints(win->GetSizeConstraints());
                  }
                }),
                data);
          }
          self->ApplyGeometry();
          self->ApplyWindowIcon();
          self->ApplyX11InitialProperties();
        }),
        this);
    g_signal_connect(
        widget_, "map", G_CALLBACK(+[](GtkWidget*, gpointer data) {
          static_cast<NativeWindowLinux*>(data)->ApplyX11MappedProperties();
        }),
        this);
    g_signal_connect(
        widget_, "unrealize", G_CALLBACK(+[](GtkWidget*, gpointer data) {
          auto* self = static_cast<NativeWindowLinux*>(data);
          if (self->frame_clock_) {
            g_signal_handlers_disconnect_by_data(self->frame_clock_, self);
            g_clear_object(&self->frame_clock_);
          }
          if (self->surface_)
            g_signal_handlers_disconnect_by_data(self->surface_, self);
          self->surface_ = nullptr;
        }),
        this);
  }

  ~NativeWindowLinux() override {
    ClearProgressBar();
    ClearBackgroundCssProvider();
    if (frame_clock_) {
      g_signal_handlers_disconnect_by_data(frame_clock_, this);
      g_clear_object(&frame_clock_);
    }
    if (widget_) {
      if (menu_key_controller_) {
        g_signal_handlers_disconnect_by_data(menu_key_controller_, this);
        menu_key_controller_ = nullptr;
      }
      if (surface_) g_signal_handlers_disconnect_by_data(surface_, this);
      g_signal_handlers_disconnect_by_data(widget_, this);
      gtk_window_destroy(GTK_WINDOW(widget_));
    }
  }
  void Close() override {
    if (closable()) NotifyWindowCloseButtonClicked();
  }
  void CloseImmediately() override {
    if (!widget_ || IsClosed()) return;
    ClearProgressBar();
    ClearBackgroundCssProvider();
    auto* widget = widget_;
    widget_ = nullptr;
    if (menu_key_controller_) {
      g_signal_handlers_disconnect_by_data(menu_key_controller_, this);
      menu_key_controller_ = nullptr;
    }
    if (frame_clock_) {
      g_signal_handlers_disconnect_by_data(frame_clock_, this);
      g_clear_object(&frame_clock_);
    }
    if (surface_) g_signal_handlers_disconnect_by_data(surface_, this);
    surface_ = nullptr;
    g_signal_handlers_disconnect_by_data(widget, this);
    gtk_window_destroy(GTK_WINDOW(widget));
    NotifyWindowClosed();
  }
  void Focus(bool focus) override {
    if (!widget_) return;
    if (focus)
      gtk_window_present(GTK_WINDOW(widget_));
    else
      Unsupported("focus(false)");
  }
  bool IsFocused() override {
    return widget_ && gtk_window_is_active(GTK_WINDOW(widget_));
  }
  void Show() override {
    if (!widget_) return;
    gtk_window_present(GTK_WINDOW(widget_));
    NotifyWindowShow();
  }
  void ShowInactive() override {
    if (!widget_) return;
    // Mapping without an activation request lets the compositor choose focus.
    gtk_widget_set_visible(widget_, TRUE);
    NotifyWindowShow();
  }
  void Hide() override {
    if (!widget_) return;
    gtk_widget_set_visible(widget_, FALSE);
    NotifyWindowHide();
  }
  bool IsVisible() override {
    return widget_ && gtk_widget_get_visible(widget_);
  }
  bool IsEnabled() override {
    return widget_ && gtk_widget_get_sensitive(widget_);
  }
  void SetEnabled(bool enable) override {
    if (widget_) gtk_widget_set_sensitive(widget_, enable);
  }
  void Maximize() override {
    if (widget_) gtk_window_maximize(GTK_WINDOW(widget_));
  }
  void Unmaximize() override {
    if (widget_) gtk_window_unmaximize(GTK_WINDOW(widget_));
  }
  bool IsMaximized() const override { return maximized_; }
  void Minimize() override {
    if (widget_) gtk_window_minimize(GTK_WINDOW(widget_));
  }
  void Restore() override {
    if (widget_) gtk_window_unminimize(GTK_WINDOW(widget_));
  }
  bool IsMinimized() const override { return minimized_; }
  void SetFullScreen(bool fullscreen) override {
    if (!widget_ || (fullscreen && !fullscreenable_)) return;
    if (fullscreen)
      gtk_window_fullscreen(GTK_WINDOW(widget_));
    else
      gtk_window_unfullscreen(GTK_WINDOW(widget_));
  }
  bool IsFullscreen() const override { return fullscreen_; }
  void SetBounds(const gfx::Rect& bounds, bool animate) override {
    if (!widget_) return;
    const int w = std::max(1, bounds.width());
    const int h = std::max(1, bounds.height());
    gtk_window_set_default_size(GTK_WINDOW(widget_), w, h);
    const bool position_changed =
        (bounds.x() != bounds_.x() || bounds.y() != bounds_.y() ||
         bounds.x() != 0 || bounds.y() != 0);
    if (!gtk_widget_get_mapped(widget_)) {
      bounds_ = gfx::Rect(bounds.x(), bounds.y(), w, h);
      normal_bounds_ = bounds_;
      if (position_changed) {
        pending_x_ = bounds.x();
        pending_y_ = bounds.y();
        has_pending_position_ = true;
      }
      return;
    }
    if (position_changed) {
      if (MoveX11Window(bounds.x(), bounds.y())) {
        bounds_.set_origin(gfx::Point(bounds.x(), bounds.y()));
        if (!maximized_ && !fullscreen_) normal_bounds_.set_origin(bounds_.origin());
      } else {
        Unsupported("absolute window positioning");
      }
    }
  }
  gfx::Rect GetBounds() const override {
    if (!widget_ || !gtk_widget_get_mapped(widget_)) {
      return bounds_;
    }
    const int w = gtk_widget_get_width(widget_);
    const int h = gtk_widget_get_height(widget_);
    if (w <= 0 || h <= 0) {
      return bounds_;
    }
    int x = 0;
    int y = 0;
    if (QueryX11Position(&x, &y)) {
      return gfx::Rect(x, y, w, h);
    }
    return gfx::Rect(0, 0, w, h);
  }
  gfx::Size GetContentSize() const override {
    if (!widget_) return bounds_.size();
    auto* content =
        GTK_WIDGET(g_object_get_data(G_OBJECT(widget_), "lynxtron-content"));
    int menu_height = 0;
    if (auto* menu =
            GTK_WIDGET(g_object_get_data(G_OBJECT(widget_), "lynxtron-menu"));
        menu && gtk_widget_get_visible(menu))
      menu_height = gtk_widget_get_height(menu);
    int width = content ? gtk_widget_get_width(content) : 0;
    int height = content ? gtk_widget_get_height(content) : 0;
    if (!gtk_widget_get_mapped(widget_) || width <= 0 || height <= 0) {
      gtk_window_get_default_size(GTK_WINDOW(widget_), &width, &height);
      if (width <= 0 || height <= 0) {
        width = bounds_.width();
        height = bounds_.height();
      }
    }
    return gfx::Size(std::max(1, width), std::max(1, height - menu_height));
  }
  void SetContentSize(const gfx::Size& size, bool) override {
    if (!widget_) return;
    int menu_height = 0;
    if (auto* menu =
            GTK_WIDGET(g_object_get_data(G_OBJECT(widget_), "lynxtron-menu"));
        menu && gtk_widget_get_visible(menu))
      menu_height = gtk_widget_get_height(menu);
    const int w = std::max(1, size.width());
    const int h = std::max(1, size.height() + menu_height);
    gtk_window_set_default_size(GTK_WINDOW(widget_), w, h);
    if (!gtk_widget_get_mapped(widget_)) {
      bounds_ = gfx::Rect(0, 0, w, h);
      normal_bounds_ = bounds_;
    }
  }
  gfx::Rect GetContentBounds() const override {
    return gfx::Rect(gfx::Point(), GetContentSize());
  }
  float GetDevicePixelRatio() const override {
    if (surface_) return gdk_surface_get_scale(surface_);
    return widget_ ? gtk_widget_get_scale_factor(widget_) : 1.0f;
  }
  gfx::Rect GetNormalBounds() const override { return normal_bounds_; }
  void SetResizable(bool resizable) override {
    set_resizable(resizable);
    if (widget_) gtk_window_set_resizable(GTK_WINDOW(widget_), resizable);
    ApplyFunctions();
  }
  void MoveTop() override {
    if (widget_) gtk_window_present(GTK_WINDOW(widget_));
  }
  bool IsResizable() const override { return resizable(); }
  void SetMovable(bool movable) override {
    movable_ = movable;
    ApplyFunctions();
  }
  bool IsMovable() const override { return movable_; }
  void SetMinimizable(bool minimizable) override {
    set_minimizable(minimizable);
    ApplyFunctions();
  }
  bool IsMinimizable() const override { return minimizable(); }
  void SetMaximizable(bool maximizable) override {
    set_maximizable(maximizable);
    ApplyFunctions();
  }
  bool IsMaximizable() const override { return maximizable(); }
  void SetFullScreenable(bool fullscreenable) override {
    fullscreenable_ = fullscreenable;
  }
  bool IsFullScreenable() const override { return fullscreenable_; }
  void SetClosable(bool closable) override {
    set_closable(closable);
    ApplyFunctions();
  }
  bool IsClosable() const override { return closable(); }
  void SetAlwaysOnTop(ui::ZOrderLevel z_order, const std::string& level,
                      int relativeLevel) override {
    const ui::ZOrderLevel previous = z_order_;
    z_order_ = z_order;
    const bool above = z_order_ != ui::ZOrderLevel::kNormal;
    if (surface_ && !SetEwmhState("_NET_WM_STATE_ABOVE", above)) {
      Unsupported("always-on-top");
      z_order_ = ui::ZOrderLevel::kNormal;
      return;
    }
    if (previous != z_order_) {
      NotifyWindowAlwaysOnTopChanged();
    }
  }
  ui::ZOrderLevel GetZOrderLevel() const override { return z_order_; }
  void Center() override {
    if (!widget_) return;
    gfx::Rect work_area(0, 0, 1280, 800);
    if (auto* screen = display::Screen::Get()) {
      work_area = screen->GetPrimaryDisplay().work_area();
      if (work_area.IsEmpty()) {
        work_area = screen->GetPrimaryDisplay().bounds();
      }
    }
    const gfx::Rect current = GetBounds();
    const int x = work_area.x() + std::max(0, (work_area.width() - current.width()) / 2);
    const int y = work_area.y() + std::max(0, (work_area.height() - current.height()) / 2);
    SetBounds(gfx::Rect(x, y, current.width(), current.height()), false);
  }
  void SetTitle(const std::string& title) override {
    title_ = title;
    if (widget_) gtk_window_set_title(GTK_WINDOW(widget_), title.c_str());
  }
  std::string GetTitle() const override { return title_; }
  void SetIcon(api::NativeImage* icon) override {
    window_icon_ = icon ? icon->image() : gfx::Image();
    ApplyWindowIcon();
  }
  void SetBackgroundColor(SkColor background_color) override {
    NativeWindow::SetBackgroundColor(background_color);
    ApplyBackgroundColor();
  }
  void SetAutoHideMenuBar(bool auto_hide) override {
    auto_hide_menu_bar_ = auto_hide;
    if (auto_hide) {
      menu_bar_visible_ = false;
    } else {
      menu_bar_visible_ = true;
    }
    UpdateMenuBarVisibility();
  }
  bool IsMenuBarAutoHide() override { return auto_hide_menu_bar_; }
  bool IsMenuBarVisible() override {
    if (!widget_) return menu_bar_visible_;
    if (auto* menu =
            GTK_WIDGET(g_object_get_data(G_OBJECT(widget_), "lynxtron-menu"))) {
      return gtk_widget_get_visible(menu);
    }
    return menu_bar_visible_;
  }
  void FlashFrame(bool flash) override {
    flash_frame_ = flash;
    if (surface_ && !SetEwmhState("_NET_WM_STATE_DEMANDS_ATTENTION", flash)) {
      Unsupported("flashFrame");
    }
  }
  void SetSkipTaskbar(bool skip) override {
    skip_taskbar_ = skip;
    if (surface_ && !SetEwmhState("_NET_WM_STATE_SKIP_TASKBAR", skip)) {
      Unsupported("skipTaskbar");
    }
  }
  void SetExcludedFromShownWindowsMenu(bool excluded) override {
    excluded_from_shown_windows_menu_ = excluded;
  }
  bool IsExcludedFromShownWindowsMenu() override {
    return excluded_from_shown_windows_menu_;
  }
  void SetSimpleFullScreen(bool simple_fullscreen) override {
    simple_fullscreen_ = simple_fullscreen;
    SetFullScreen(simple_fullscreen);
  }
  bool IsSimpleFullScreen() override { return simple_fullscreen_; }
  void SetHasShadow(bool has_shadow) override { has_shadow_ = has_shadow; }
  bool HasShadow() override { return has_shadow_; }
  void SetOpacity(const double opacity) override {
    opacity_ = std::clamp(opacity, 0.0, 1.0);
    if (widget_) gtk_widget_set_opacity(widget_, opacity_);
  }
  double GetOpacity() override { return opacity_; }
  void SetFocusable(bool focusable) override {
    focusable_ = focusable;
    if (widget_) gtk_widget_set_focusable(widget_, focusable);
    if (!focusable) Unsupported("non-activatable toplevel");
  }
  bool IsFocusable() const override { return focusable_; }
  void SetParentWindow(NativeWindow* parent) override {
    if (!widget_) return;
    GtkWindow* parent_window = nullptr;
    if (parent && !parent->IsClosed() && !parent->IsWindowless()) {
      if (auto* handle = parent->GetNativeWindowHandle();
          handle && GTK_IS_WINDOW(handle)) {
        parent_window = GTK_WINDOW(handle);
      }
    }
    gtk_window_set_transient_for(GTK_WINDOW(widget_), parent_window);
  }
  NativeWindowHandle GetNativeWindowHandle() const override { return widget_; }
  void SetProgressBar(double progress, const ProgressState state) override {
    const bool visible =
        progress >= 0.0 && state != ProgressState::kNone;
    const double clamped = visible ? std::clamp(progress, 0.0, 1.0) : 0.0;
    const bool urgent = state == ProgressState::kError;
    EmitLauncherProgress(visible, clamped, urgent);
    progress_visible_ = visible;
  }
  void SetVisibleOnAllWorkspaces(bool visible, bool visibleOnFullScreen,
                                 bool skipTransformProcessType) override {
    visible_on_all_workspaces_ = visible;
    if (surface_ && !SetEwmhState("_NET_WM_STATE_STICKY", visible)) {
      Unsupported("visibleOnAllWorkspaces");
      visible_on_all_workspaces_ = false;
    }
  }
  bool IsVisibleOnAllWorkspaces() override {
    return visible_on_all_workspaces_;
  }

  void SetSizeConstraints(const SizeConstraints& constraints) override {
    NativeWindow::SetSizeConstraints(constraints);
    ApplyGeometry();
  }

 private:
  static void Unsupported(const char* operation) {
    LOG(WARNING) << "GTK4 Linux capability is unavailable: " << operation;
  }
  void ClearProgressBar() {
    if (progress_visible_) {
      EmitLauncherProgress(false, 0.0, false);
      progress_visible_ = false;
    }
    g_clear_object(&launcher_bus_);
  }
  void EmitLauncherProgress(bool visible, double progress, bool urgent) {
    if (!launcher_bus_ || g_dbus_connection_is_closed(launcher_bus_)) {
      g_clear_object(&launcher_bus_);
      GError* error = nullptr;
      launcher_bus_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
      if (error) {
        g_error_free(error);
        return;
      }
      if (!launcher_bus_) return;
    }
    std::string app_name;
    if (auto* app = Application::Get()) {
      app_name = app->GetName();
    }
    std::string desktop_id;
    std::string object_suffix;
    for (unsigned char ch : app_name) {
      if (std::isalnum(ch)) {
        const char lower = static_cast<char>(std::tolower(ch));
        desktop_id.push_back(lower);
        object_suffix.push_back(lower);
      } else if (ch == '-' || ch == '_') {
        desktop_id.push_back(static_cast<char>(ch));
        object_suffix.push_back('_');
      }
    }
    if (desktop_id.empty()) {
      desktop_id = "lynxtron";
      object_suffix = "lynxtron";
    }
    const std::string app_uri = "application://" + desktop_id + ".desktop";
    const std::string obj_path =
        "/com/canonical/unity/launcherentry/" + object_suffix;
    GVariantBuilder props;
    g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&props, "{sv}", "progress",
                          g_variant_new_double(progress));
    g_variant_builder_add(&props, "{sv}", "progress-visible",
                          g_variant_new_boolean(visible ? TRUE : FALSE));
    if (urgent) {
      g_variant_builder_add(&props, "{sv}", "urgent",
                            g_variant_new_boolean(TRUE));
    }
    g_dbus_connection_emit_signal(
        launcher_bus_, nullptr, obj_path.c_str(),
        "com.canonical.Unity.LauncherEntry", "Update",
        g_variant_new("(sa{sv})", app_uri.c_str(), &props), nullptr);
  }
  void ClearBackgroundCssProvider() {
    if (!bg_css_provider_) return;
    if (auto* display = bg_css_display_ ? bg_css_display_ : gdk_display_get_default()) {
      gtk_style_context_remove_provider_for_display(
          display, GTK_STYLE_PROVIDER(bg_css_provider_));
    }
    bg_css_display_ = nullptr;
    g_clear_object(&bg_css_provider_);
  }
  void ApplyBackgroundColor() {
    if (!widget_) return;
    auto* display = gtk_widget_get_display(widget_);
    if (!display) return;
    if (!bg_css_provider_) {
      bg_css_provider_ = gtk_css_provider_new();
      bg_css_display_ = display;
      gtk_style_context_add_provider_for_display(
          display, GTK_STYLE_PROVIDER(bg_css_provider_),
          GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    std::string css;
    if (transparent()) {
      css = "window." + css_class_ +
            " { background-color: transparent; background-image: none; }\n";
    } else {
      const SkColor color = GetBackgroundColor();
      const unsigned r = SkColorGetR(color);
      const unsigned g = SkColorGetG(color);
      const unsigned b = SkColorGetB(color);
      const unsigned a = SkColorGetA(color);
      const double alpha = static_cast<double>(a) / 255.0;
      const double lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
      const bool is_dark = (a > 0 && lum < 0.5);
      char rgba[64];
      std::snprintf(rgba, sizeof(rgba), "rgba(%u, %u, %u, %.3f)", r, g, b, alpha);
      const char* fg = is_dark ? "#e6e9f2" : "#182026";
      const char* hover =
          is_dark ? "rgba(255, 255, 255, 0.10)" : "rgba(0, 0, 0, 0.08)";
      css = "window." + css_class_ + " { background-color: " + rgba +
            "; background-image: none; }\n"
            "window." +
            css_class_ + " popovermenubar { background-color: " + rgba +
            "; color: " + fg + "; border-bottom: 1px solid " + hover + "; }\n"
            "window." +
            css_class_ + " popovermenubar > item { color: " + fg + "; }\n"
            "window." +
            css_class_ +
            " popovermenubar > item:hover, window." + css_class_ +
            " popovermenubar > item:selected { background-color: " + hover +
            "; }\n";
      if (auto* settings = gtk_settings_get_for_display(display)) {
        g_object_set(settings, "gtk-application-prefer-dark-theme",
                     is_dark ? TRUE : FALSE, nullptr);
      }
    }
    gtk_css_provider_load_from_string(bg_css_provider_, css.c_str());
  }
  bool GetX11Window(Display** out_display, ::Window* out_xid) const {
    if (!surface_ || !GDK_IS_X11_SURFACE(surface_)) return false;
    auto* display = gdk_surface_get_display(surface_);
    if (!display || !GDK_IS_X11_DISPLAY(display)) return false;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    Display* xdisplay = gdk_x11_display_get_xdisplay(display);
    ::Window xid = gdk_x11_surface_get_xid(surface_);
    G_GNUC_END_IGNORE_DEPRECATIONS
    if (!xdisplay || !xid) return false;
    *out_display = xdisplay;
    *out_xid = xid;
    return true;
  }
  bool MoveX11Window(int x, int y) const {
    Display* xdisplay = nullptr;
    ::Window xid = 0;
    if (!GetX11Window(&xdisplay, &xid)) return false;
    XMoveWindow(xdisplay, xid, x, y);
    XFlush(xdisplay);
    return true;
  }
  bool QueryX11Position(int* out_x, int* out_y) const {
    Display* xdisplay = nullptr;
    ::Window xid = 0;
    if (!GetX11Window(&xdisplay, &xid)) return false;
    int rx = 0;
    int ry = 0;
    ::Window child = 0;
    if (!XTranslateCoordinates(xdisplay, xid, DefaultRootWindow(xdisplay), 0, 0,
                               &rx, &ry, &child)) {
      return false;
    }
    *out_x = rx;
    *out_y = ry;
    return true;
  }
  bool SetEwmhState(const char* atom_name, bool enable) const {
    Display* xdisplay = nullptr;
    ::Window xid = 0;
    if (!GetX11Window(&xdisplay, &xid)) return false;
    Atom wm_state = XInternAtom(xdisplay, "_NET_WM_STATE", False);
    Atom state_atom = XInternAtom(xdisplay, atom_name, False);
    if (!widget_ || !gtk_widget_get_mapped(widget_)) {
      // Update _NET_WM_STATE property directly before initial map.
      Atom actual_type = 0;
      int actual_format = 0;
      unsigned long nitems = 0;
      unsigned long bytes_after = 0;
      unsigned char* prop = nullptr;
      std::vector<Atom> atoms;
      if (XGetWindowProperty(xdisplay, xid, wm_state, 0, 64, False, XA_ATOM,
                             &actual_type, &actual_format, &nitems,
                             &bytes_after, &prop) == Success &&
          prop) {
        if (actual_type == XA_ATOM && actual_format == 32) {
          auto* existing = reinterpret_cast<Atom*>(prop);
          atoms.assign(existing, existing + nitems);
        }
        XFree(prop);
      }
      auto it = std::find(atoms.begin(), atoms.end(), state_atom);
      if (enable && it == atoms.end()) {
        atoms.push_back(state_atom);
      } else if (!enable && it != atoms.end()) {
        atoms.erase(it);
      }
      if (atoms.empty()) {
        XDeleteProperty(xdisplay, xid, wm_state);
      } else {
        XChangeProperty(xdisplay, xid, wm_state, XA_ATOM, 32, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(atoms.data()),
                        static_cast<int>(atoms.size()));
      }
      XFlush(xdisplay);
      return true;
    }
    XEvent ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.xclient.type = ClientMessage;
    ev.xclient.window = xid;
    ev.xclient.message_type = wm_state;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = enable ? 1 : 0;  // _NET_WM_STATE_ADD / REMOVE
    ev.xclient.data.l[1] = static_cast<long>(state_atom);
    ev.xclient.data.l[2] = 0;
    ev.xclient.data.l[3] = 1;  // source indication: normal application
    XSendEvent(xdisplay, DefaultRootWindow(xdisplay), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(xdisplay);
    return true;
  }
  bool ApplyX11SizeHints(const SizeConstraints& constraints) const {
    Display* xdisplay = nullptr;
    ::Window xid = 0;
    if (!GetX11Window(&xdisplay, &xid)) return false;
    XSizeHints* hints = XAllocSizeHints();
    if (!hints) return false;
    long supplied = 0;
    XGetWMNormalHints(xdisplay, xid, hints, &supplied);
    if (constraints.HasMinimumSize()) {
      const gfx::Size min = constraints.GetMinimumSize();
      hints->flags |= PMinSize;
      hints->min_width = std::max(1, min.width());
      hints->min_height = std::max(1, min.height());
    } else {
      hints->flags &= ~PMinSize;
    }
    if (constraints.HasMaximumSize()) {
      const gfx::Size max = constraints.GetMaximumSize();
      hints->flags |= PMaxSize;
      hints->max_width = max.width() > 0 ? max.width() : INT_MAX;
      hints->max_height = max.height() > 0 ? max.height() : INT_MAX;
    } else {
      hints->flags &= ~PMaxSize;
    }
    XSetWMNormalHints(xdisplay, xid, hints);
    XFree(hints);
    XFlush(xdisplay);
    return true;
  }
  void ApplyX11InitialProperties() {
    if (z_order_ != ui::ZOrderLevel::kNormal) {
      SetEwmhState("_NET_WM_STATE_ABOVE", true);
    }
    if (skip_taskbar_) {
      SetEwmhState("_NET_WM_STATE_SKIP_TASKBAR", true);
    }
    if (visible_on_all_workspaces_) {
      SetEwmhState("_NET_WM_STATE_STICKY", true);
    }
    if (flash_frame_) {
      SetEwmhState("_NET_WM_STATE_DEMANDS_ATTENTION", true);
    }
    if (has_pending_position_) {
      MoveX11Window(pending_x_, pending_y_);
    }
  }
  void ApplyX11MappedProperties() {
    ApplyX11SizeHints(GetSizeConstraints());
    if (z_order_ != ui::ZOrderLevel::kNormal) {
      SetEwmhState("_NET_WM_STATE_ABOVE", true);
    }
    if (skip_taskbar_) {
      SetEwmhState("_NET_WM_STATE_SKIP_TASKBAR", true);
    }
    if (visible_on_all_workspaces_) {
      SetEwmhState("_NET_WM_STATE_STICKY", true);
    }
    if (flash_frame_) {
      SetEwmhState("_NET_WM_STATE_DEMANDS_ATTENTION", true);
    }
    if (has_pending_position_) {
      MoveX11Window(pending_x_, pending_y_);
      has_pending_position_ = false;
    }
  }
  void ApplyWindowIcon() {
    Display* xdisplay = nullptr;
    ::Window xid = 0;
    if (!GetX11Window(&xdisplay, &xid)) return;
    Atom net_wm_icon = XInternAtom(xdisplay, "_NET_WM_ICON", False);
    if (window_icon_.IsEmpty()) {
      XDeleteProperty(xdisplay, xid, net_wm_icon);
      return;
    }
    const SkBitmap* bitmap = window_icon_.ToSkBitmap();
    if (!bitmap || bitmap->width() <= 0 || bitmap->height() <= 0 ||
        bitmap->width() > 1024 || bitmap->height() > 1024) {
      return;
    }
    const int w = bitmap->width();
    const int h = bitmap->height();
    std::vector<unsigned long> data;
    data.reserve(2 + static_cast<size_t>(w) * h);
    data.push_back(static_cast<unsigned long>(w));
    data.push_back(static_cast<unsigned long>(h));
    for (int y = 0; y < h; ++y) {
      for (int x = 0; x < w; ++x) {
        const SkColor c = bitmap->getColor(x, y);
        const unsigned long argb =
            (static_cast<unsigned long>(SkColorGetA(c)) << 24) |
            (static_cast<unsigned long>(SkColorGetR(c)) << 16) |
            (static_cast<unsigned long>(SkColorGetG(c)) << 8) |
            static_cast<unsigned long>(SkColorGetB(c));
        data.push_back(argb);
      }
    }
    XChangeProperty(xdisplay, xid, net_wm_icon, XA_CARDINAL, 32,
                    PropModeReplace,
                    reinterpret_cast<const unsigned char*>(data.data()),
                    static_cast<int>(data.size()));
    XFlush(xdisplay);
  }
  void UpdateMenuBarVisibility() {
    if (!widget_) return;
    if (auto* menu =
            GTK_WIDGET(g_object_get_data(G_OBJECT(widget_), "lynxtron-menu"))) {
      gtk_widget_set_visible(menu, menu_bar_visible_);
    }
  }
  void ApplyFunctions() {
    // GTK/GDK exposes resizability and deletability, not per-WM move/minimize
    // controls.
    if (surface_)
      gdk_toplevel_set_deletable(GDK_TOPLEVEL(surface_), closable());
  }
  void ApplyGeometry() {
    if (!widget_) return;
    auto constraints = GetSizeConstraints();
    auto min = constraints.GetMinimumSize();
    auto* content =
        GTK_WIDGET(g_object_get_data(G_OBJECT(widget_), "lynxtron-content"));
    if (content) {
      gtk_widget_set_size_request(
          content, constraints.HasMinimumSize() ? min.width() : -1,
          constraints.HasMinimumSize() ? min.height() : -1);
    }
    if (constraints.HasMaximumSize()) {
      if (surface_ && !ApplyX11SizeHints(constraints)) {
        Unsupported("maximum size constraint");
      }
    } else if (surface_) {
      ApplyX11SizeHints(constraints);
    }
    ApplyFunctions();
  }
  void UpdateSize() {
    auto current = GetBounds();
    if (current.size() == bounds_.size()) return;
    bounds_ = current;
    if (!maximized_ && !fullscreen_) normal_bounds_ = current;
    NotifyWindowResize();
    NotifyWindowResized();
  }
  void UpdateState() {
    auto state = gdk_toplevel_get_state(GDK_TOPLEVEL(surface_));
    bool maximized = state & GDK_TOPLEVEL_STATE_MAXIMIZED;
    bool minimized = state & GDK_TOPLEVEL_STATE_MINIMIZED;
    bool fullscreen = state & GDK_TOPLEVEL_STATE_FULLSCREEN;
    if (maximized_ != maximized) {
      maximized_ = maximized;
      if (maximized)
        NotifyWindowMaximize();
      else
        NotifyWindowUnmaximize();
    }
    if (minimized_ != minimized) {
      minimized_ = minimized;
      if (minimized)
        NotifyWindowMinimize();
      else
        NotifyWindowRestore();
    }
    if (fullscreen_ != fullscreen) {
      fullscreen_ = fullscreen;
      if (fullscreen)
        NotifyWindowEnterFullScreen();
      else
        NotifyWindowLeaveFullScreen();
    }
  }
  gfx::Rect ContentBoundsToWindowBounds(
      const gfx::Rect& bounds) const override {
    auto outer = GetBounds();
    auto content = GetContentBounds();
    return gfx::Rect(bounds.x() - content.x() + outer.x(),
                     bounds.y() - content.y() + outer.y(),
                     bounds.width() - content.width() + outer.width(),
                     bounds.height() - content.height() + outer.height());
  }
  gfx::Rect WindowBoundsToContentBounds(
      const gfx::Rect& bounds) const override {
    auto outer = GetBounds();
    auto content = GetContentBounds();
    return gfx::Rect(
        bounds.x() - outer.x() + content.x(),
        bounds.y() - outer.y() + content.y(),
        std::max(1, bounds.width() - outer.width() + content.width()),
        std::max(1, bounds.height() - outer.height() + content.height()));
  }

  GtkWidget* widget_ = nullptr;
  GdkSurface* surface_ = nullptr;
  GdkFrameClock* frame_clock_ = nullptr;
  GtkEventController* menu_key_controller_ = nullptr;
  GtkCssProvider* bg_css_provider_ = nullptr;
  GdkDisplay* bg_css_display_ = nullptr;
  std::string css_class_;
  gfx::Image window_icon_;
  bool auto_hide_menu_bar_ = false;
  bool menu_bar_visible_ = true;
  bool alt_tap_armed_ = false;
  gfx::Rect normal_bounds_;
  gfx::Rect bounds_;
  std::string title_;
  ui::ZOrderLevel z_order_ = ui::ZOrderLevel::kNormal;
  double opacity_ = 1.0;
  bool maximized_ = false;
  bool minimized_ = false;
  bool fullscreen_ = false;
  bool movable_ = true;
  bool fullscreenable_ = true;
  bool excluded_from_shown_windows_menu_ = false;
  bool simple_fullscreen_ = false;
  bool has_shadow_ = true;
  bool focusable_ = true;
  bool visible_on_all_workspaces_ = false;
  bool skip_taskbar_ = false;
  bool flash_frame_ = false;
  bool has_pending_position_ = false;
  int pending_x_ = 0;
  int pending_y_ = 0;
  GDBusConnection* launcher_bus_ = nullptr;
  bool progress_visible_ = false;
};

}  // namespace

NativeWindow* NativeWindow::Create(const gin_helper::Dictionary& options,
                                   NativeWindow* parent) {
  return new NativeWindowLinux(options, parent);
}

}  // namespace lynxtron
