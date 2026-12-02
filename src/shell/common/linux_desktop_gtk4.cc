// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License, Version 2.0.
#include <gtk/gtk.h>

#include <optional>
#include <string>

#include "base/strings/utf_string_conversions.h"
#include "shell/app/native_window.h"
#include "shell/app/window_list.h"
#include "shell/common/linux_desktop.h"
#include "shell/ui/lynxtron_menu_model.h"

namespace lynxtron {
namespace {
base::WeakPtr<LynxtronMenuModel> application_menu;
guint refresh_idle_id = 0;
bool menu_shutting_down = false;
struct MenuAction {
  base::WeakPtr<LynxtronMenuModel> model;
  size_t index;
  int command_id;
};
std::optional<size_t> ResolveMenuIndex(const MenuAction* action) {
  if (!action || !action->model) return std::nullopt;
  const size_t count = action->model->GetItemCount();
  if (action->index < count &&
      action->model->GetCommandIdAt(action->index) == action->command_id) {
    return action->index;
  }
  for (size_t i = 0; i < count; ++i) {
    if (action->model->GetCommandIdAt(i) == action->command_id) {
      return i;
    }
  }
  return std::nullopt;
}
void Activate(MenuAction* action) {
  auto resolved = ResolveMenuIndex(action);
  if (!resolved || !action->model->IsEnabledAt(*resolved)) return;
  action->model->ActivatedAt(*resolved, 0);
}
std::string TranslateAcceleratorKeyName(const std::string& key_name) {
  if (key_name == "Space") return "space";
  if (key_name == "Enter" || key_name == "Return") return "Return";
  if (key_name == "Backspace") return "BackSpace";
  if (key_name == "Plus") return "plus";
  if (key_name == "Minus") return "minus";
  if (key_name == "Escape" || key_name == "Esc") return "Escape";
  if (key_name == "Tab") return "Tab";
  if (key_name == "Delete") return "Delete";
  if (key_name == "Insert") return "Insert";
  if (key_name == "Home") return "Home";
  if (key_name == "End") return "End";
  if (key_name == "PageUp") return "Page_Up";
  if (key_name == "PageDown") return "Page_Down";
  if (key_name == "Up") return "Up";
  if (key_name == "Down") return "Down";
  if (key_name == "Left") return "Left";
  if (key_name == "Right") return "Right";
  return key_name;
}
GMenu* BuildMenu(LynxtronMenuModel* model, GSimpleActionGroup* actions,
                 GtkShortcutController* shortcuts, size_t& serial) {
  auto* menu = g_menu_new();
  auto* section = g_menu_new();
  for (size_t index = 0; model && index < model->GetItemCount(); ++index) {
    if (!model->IsVisibleAt(index)) continue;
    auto type = model->GetTypeAt(index);
    if (type == LynxtronMenuModel::TYPE_SEPARATOR) {
      if (g_menu_model_get_n_items(G_MENU_MODEL(section)))
        g_menu_append_section(menu, nullptr, G_MENU_MODEL(section));
      g_object_unref(section);
      section = g_menu_new();
      continue;
    }
    auto label = base::UTF16ToUTF8(model->GetLabelAt(index));
    if (type == LynxtronMenuModel::TYPE_SUBMENU) {
      auto* submenu = BuildMenu(model->GetSubmenuModelAt(index), actions,
                                shortcuts, serial);
      g_menu_append_submenu(section, label.c_str(), G_MENU_MODEL(submenu));
      g_object_unref(submenu);
      continue;
    }
    std::string name = "item" + std::to_string(serial++);
    std::string detailed = "lynxmenu." + name;
    bool checked_type = type == LynxtronMenuModel::TYPE_CHECK ||
                        type == LynxtronMenuModel::TYPE_RADIO;
    auto* action =
        checked_type ? g_simple_action_new_stateful(
                           name.c_str(), nullptr,
                           g_variant_new_boolean(model->IsItemCheckedAt(index)))
                     : g_simple_action_new(name.c_str(), nullptr);
    g_simple_action_set_enabled(action, model->IsEnabledAt(index));
    const int command_id = model->GetCommandIdAt(index);
    auto* data = new MenuAction{model->GetWeakPtr(), index, command_id};
    g_signal_connect_data(
        action, "activate",
        G_CALLBACK(+[](GSimpleAction* action, GVariant*, gpointer user) {
          auto* data = static_cast<MenuAction*>(user);
          Activate(data);
          if (g_action_get_state_type(G_ACTION(action))) {
            if (auto resolved = ResolveMenuIndex(data)) {
              g_simple_action_set_state(
                  action, g_variant_new_boolean(
                              data->model->IsItemCheckedAt(*resolved)));
            }
          }
        }),
        data,
        +[](gpointer user, GClosure*) {
          delete static_cast<MenuAction*>(user);
        },
        GConnectFlags(0));
    g_action_map_add_action(G_ACTION_MAP(actions), G_ACTION(action));
    g_object_unref(action);
    g_menu_append(section, label.c_str(), detailed.c_str());
    ui::Accelerator accelerator;
    if (model->ShouldRegisterAcceleratorAt(index) &&
        model->GetAcceleratorAtWithParams(index, true, &accelerator)) {
      std::string key_name = TranslateAcceleratorKeyName(accelerator.key());
      guint key = gdk_keyval_from_name(key_name.c_str());
      GdkModifierType modifiers =
          GdkModifierType((accelerator.IsCtrlDown() ? GDK_CONTROL_MASK : 0) |
                          (accelerator.IsShiftDown() ? GDK_SHIFT_MASK : 0) |
                          (accelerator.IsAltDown() ? GDK_ALT_MASK : 0) |
                          (accelerator.IsCmdDown() ? GDK_SUPER_MASK : 0));
      if (key) {
        auto* retained = new MenuAction{model->GetWeakPtr(), index, command_id};
        auto* callback = gtk_callback_action_new(
            +[](GtkWidget*, GVariant*, gpointer user) -> gboolean {
              Activate(static_cast<MenuAction*>(user));
              return TRUE;
            },
            retained,
            +[](gpointer user) { delete static_cast<MenuAction*>(user); });
        gtk_shortcut_controller_add_shortcut(
            shortcuts,
            gtk_shortcut_new(gtk_keyval_trigger_new(key, modifiers), callback));
      }
    }
  }
  if (g_menu_model_get_n_items(G_MENU_MODEL(section)))
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(section));
  g_object_unref(section);
  return menu;
}
}  // namespace
void InitializeLinuxScreen();
void InitializeLinuxDesktop() {
  gtk_init_check();
  InitializeLinuxScreen();
}
bool EnsureLinuxDesktop() {
  if (!gtk_init_check()) return false;
  InitializeLinuxScreen();
  return true;
}
void* GetLinuxContentBox(NativeWindow* window) {
  return window && !window->IsClosed() && !window->IsWindowless()
             ? g_object_get_data(G_OBJECT(window->GetNativeWindowHandle()),
                                 "lynxtron-content")
             : nullptr;
}
void* CreateLinuxMenu(LynxtronMenuModel* model, bool menubar) {
  auto* actions = g_simple_action_group_new();
  auto* shortcuts = GTK_SHORTCUT_CONTROLLER(gtk_shortcut_controller_new());
  gtk_shortcut_controller_set_scope(shortcuts, GTK_SHORTCUT_SCOPE_GLOBAL);
  size_t serial = 0;
  auto* menu = BuildMenu(model, actions, shortcuts, serial);
  auto* widget = menubar
                     ? gtk_popover_menu_bar_new_from_model(G_MENU_MODEL(menu))
                     : gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
  gtk_widget_insert_action_group(widget, "lynxmenu", G_ACTION_GROUP(actions));
  gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(shortcuts));
  g_object_unref(actions);
  g_object_unref(menu);
  return widget;
}
void SetLinuxWindowMenu(NativeWindow* window, LynxtronMenuModel* model) {
  auto* content = GTK_BOX(GetLinuxContentBox(window));
  if (!content) return;
  auto* widget = GTK_WIDGET(window->GetNativeWindowHandle());
  if (auto* old =
          GTK_WIDGET(g_object_get_data(G_OBJECT(widget), "lynxtron-menu")))
    gtk_box_remove(content, old);
  g_object_set_data(G_OBJECT(widget), "lynxtron-menu", nullptr);
  if (!model || !model->GetItemCount()) return;
  auto* menu = GTK_WIDGET(CreateLinuxMenu(model, true));
  gtk_widget_set_visible(menu, window->IsMenuBarVisible());
  gtk_box_prepend(content, menu);
  g_object_set_data(G_OBJECT(widget), "lynxtron-menu", menu);
}
void ApplyLinuxApplicationMenu(NativeWindow* window) {
  SetLinuxWindowMenu(window, application_menu.get());
}
void RefreshLinuxMenus() {
  // JS updates the native model before its command map. Rebuild after that
  // transaction, and never destroy a menu inside its own activation callback.
  if (menu_shutting_down || refresh_idle_id != 0) return;
  refresh_idle_id = g_idle_add(
      +[](gpointer) -> gboolean {
        refresh_idle_id = 0;
        if (menu_shutting_down) return G_SOURCE_REMOVE;
        for (auto* window : WindowList::GetWindows())
          ApplyLinuxApplicationMenu(window);
        return G_SOURCE_REMOVE;
      },
      nullptr);
}
void ShutdownLinuxMenus() {
  menu_shutting_down = true;
  if (refresh_idle_id != 0) {
    g_source_remove(refresh_idle_id);
    refresh_idle_id = 0;
  }
  application_menu.reset();
}
void SetLinuxApplicationMenu(LynxtronMenuModel* model) {
  application_menu =
      model ? model->GetWeakPtr() : base::WeakPtr<LynxtronMenuModel>();
  for (auto* window : WindowList::GetWindows())
    SetLinuxWindowMenu(window, model);
}
}  // namespace lynxtron
