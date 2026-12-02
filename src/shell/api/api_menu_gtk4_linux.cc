// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License, Version 2.0.
#include <gtk/gtk.h>
#include "shell/api/api_base_window.h"
#include "shell/api/api_menu.h"
#include "shell/common/gin_helper/function_template.h"
#include "shell/common/linux_desktop.h"
namespace lynxtron::api {
namespace {
class MenuLinux : public Menu {
 public:
  explicit MenuLinux(gin::Arguments* args) : Menu(args) {
    g_weak_ref_init(&popup_focus_, nullptr);
    g_weak_ref_init(&popup_root_, nullptr);
  }
  ~MenuLinux() override {
    DisconnectPopupRoot();
    g_weak_ref_clear(&popup_root_);
    g_weak_ref_clear(&popup_focus_);
    if (popup_) {
      g_signal_handlers_disconnect_by_data(popup_, this);
      gtk_widget_unparent(popup_);
      g_object_unref(popup_);
    }
  }

 protected:
  void PopupAt(BaseWindow* window,
               int x,
               int y,
               int,
               base::OnceClosure callback) override {
    if (!EnsureLinuxDesktop() || !window || window->window()->IsWindowless()) {
      std::move(callback).Run();
      return;
    }
    if (popup_)
      ClosePopupAt(0);
    callback_ = BindSelfToClosure(std::move(callback));
    model()->MenuWillShow();
    auto* parent = GTK_WIDGET(GetLinuxContentBox(window->window()));
    if (!parent) {
      auto done = std::move(callback_);
      model()->MenuWillClose();
      if (done) std::move(done).Run();
      return;
    }
    auto* root = gtk_widget_get_root(parent);
    // A popover attached to the content box cannot infer which mixed native
    // editor owned focus. Keep only a weak reference across its lifetime.
    g_weak_ref_set(&popup_focus_, root ? gtk_root_get_focus(root) : nullptr);
    // A window can retire its popover without emitting GtkPopover::closed.
    // Complete the public popup lifetime before its parent disappears.
    g_weak_ref_set(&popup_root_, root);
    if (root) {
      popup_root_unmap_ = g_signal_connect(
          root, "unmap", G_CALLBACK(+[](GtkWidget*, gpointer user) {
            static_cast<MenuLinux*>(user)->ClosePopupAt(0);
          }), this);
      popup_root_destroy_ = g_signal_connect(
          root, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer user) {
            static_cast<MenuLinux*>(user)->ClosePopupAt(0);
          }), this);
    }
    popup_ = GTK_WIDGET(CreateLinuxMenu(model()));
    g_object_ref_sink(popup_);
    gtk_widget_set_parent(popup_, parent);
    g_signal_connect(popup_, "closed",
                     G_CALLBACK(+[](GtkPopover*, gpointer user) {
                       static_cast<MenuLinux*>(user)->ClosePopupAt(0);
                     }),
                     this);
    if (x < 0 || y < 0) {
      x = y = 0;
      auto* display = gtk_widget_get_display(parent);
      auto* seat = gdk_display_get_default_seat(display);
      auto* pointer = seat ? gdk_seat_get_pointer(seat) : nullptr;
      double px, py;
      auto* native = gtk_widget_get_native(parent);
      if (pointer && native &&
          gdk_device_get_surface_at_position(pointer, &px, &py) ==
              gtk_native_get_surface(native)) {
        graphene_point_t source{float(px), float(py)}, local;
        if (gtk_widget_compute_point(GTK_WIDGET(native), parent, &source,
                                     &local)) {
          x = local.x;
          y = local.y;
        }
      }
    }
    GdkRectangle rect{x, y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popup_), &rect);
    gtk_popover_popup(GTK_POPOVER(popup_));
  }

  void ClosePopupAt(int32_t) override {
    if (!popup_)
      return;
    auto* popup = popup_;
    DisconnectPopupRoot();
    auto* root = gtk_widget_get_root(popup);
    if (root) g_object_ref(root);
    auto* focus = GTK_WIDGET(g_weak_ref_get(&popup_focus_));
    g_weak_ref_set(&popup_focus_, nullptr);
    popup_ = nullptr;
    g_signal_handlers_disconnect_by_data(popup, this);
    gtk_popover_popdown(GTK_POPOVER(popup));
    gtk_widget_unparent(popup);
    g_object_unref(popup);
    // Restore before user callbacks, which may focus another widget, open a
    // new popup or close the window. Never retain a retired editor or activate
    // a different/inactive window on dismissal.
    if (focus && root && GTK_IS_WINDOW(root) &&
        gtk_window_is_active(GTK_WINDOW(root)) &&
        gtk_widget_get_root(focus) == root && gtk_widget_get_mapped(focus) &&
        gtk_widget_is_sensitive(focus))
      gtk_widget_grab_focus(focus);
    if (focus) g_object_unref(focus);
    if (root) g_object_unref(root);
    auto callback = std::move(callback_);
    model()->MenuWillClose();
    if (callback)
      std::move(callback).Run();
  }

 private:
  void DisconnectPopupRoot() {
    auto* root = g_weak_ref_get(&popup_root_);
    if (root) {
      if (popup_root_unmap_)
        g_signal_handler_disconnect(root, popup_root_unmap_);
      if (popup_root_destroy_)
        g_signal_handler_disconnect(root, popup_root_destroy_);
      g_object_unref(root);
    }
    popup_root_unmap_ = 0;
    popup_root_destroy_ = 0;
    g_weak_ref_set(&popup_root_, nullptr);
  }

  GWeakRef popup_root_;
  gulong popup_root_unmap_ = 0;
  gulong popup_root_destroy_ = 0;
  GWeakRef popup_focus_;
  GtkWidget* popup_ = nullptr;
  base::OnceClosure callback_;
};
}  // namespace
Menu* Menu::New(gin::Arguments* args) {
  auto* menu = new MenuLinux(args);
  gin_helper::CallMethod(args->isolate(), menu, "_init");
  return menu;
}
void Menu::SetApplicationMenu(Menu* menu) {
  SetLinuxApplicationMenu(menu ? menu->model() : nullptr);
}
}  // namespace lynxtron::api
