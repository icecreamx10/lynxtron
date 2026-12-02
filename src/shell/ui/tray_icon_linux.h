// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License Version 2.0 that can be found in the
// LICENSE file in the root directory of this source tree.

#ifndef LYNXTRON_SHELL_UI_TRAY_ICON_LINUX_H_
#define LYNXTRON_SHELL_UI_TRAY_ICON_LINUX_H_

#include <gio/gio.h>
#include <gtk/gtk.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "shell/ui/tray_icon.h"
#include "ui/gfx/image/image.h"

namespace lynxtron {

class TrayIconLinux final : public TrayIcon {
 public:
  TrayIconLinux(TrayIconObserver* observer, const std::string& guid);
  ~TrayIconLinux() override;

  void SetImage(const gfx::Image& image) override;
  void SetPressedImage(const gfx::Image& image) override;
  void SetToolTip(const std::string& tool_tip) override;
  void SetTitle(const std::string& title,
                const std::string& font_type = std::string()) override;
  std::string GetTitle() const override;
  void SetContextMenu(LynxtronMenuModel* menu) override;
  void PopUpContextMenu(LynxtronMenuModel* menu,
                        const TrayPoint& position) override;
  void CloseContextMenu() override;
  TrayBounds GetBounds() const override;
  std::string GetGUID() const override;

 private:
  struct DbusMenuEntry {
    base::WeakPtr<LynxtronMenuModel> model;
    size_t index = 0;
    int command_id = 0;
  };

  void InitDbus();
  void RegisterWithWatcher();
  void EmitSniSignal(const char* signal_name, GVariant* params = nullptr);
  void EmitMenuLayoutUpdated();
  GVariant* BuildIconPixmapVariant() const;
  GVariant* BuildMenuLayoutNode(int32_t parent_id, int32_t recursion_depth);
  GVariant* BuildMenuModelChildren(LynxtronMenuModel* model,
                                   int32_t depth_remaining,
                                   bool populate_map);
  GVariant* BuildMenuItemProps(LynxtronMenuModel* model, size_t index) const;
  void RebuildMenuIndexMap();
  void IndexMenuModel(LynxtronMenuModel* model);
  void ActivateMenuItem(int32_t id);

  static void OnSniMethodCall(GDBusConnection* connection,
                              const gchar* sender,
                              const gchar* object_path,
                              const gchar* interface_name,
                              const gchar* method_name,
                              GVariant* parameters,
                              GDBusMethodInvocation* invocation,
                              gpointer user_data);
  static GVariant* OnSniGetProperty(GDBusConnection* connection,
                                    const gchar* sender,
                                    const gchar* object_path,
                                    const gchar* interface_name,
                                    const gchar* property_name,
                                    GError** error,
                                    gpointer user_data);
  static void OnMenuMethodCall(GDBusConnection* connection,
                               const gchar* sender,
                               const gchar* object_path,
                               const gchar* interface_name,
                               const gchar* method_name,
                               GVariant* parameters,
                               GDBusMethodInvocation* invocation,
                               gpointer user_data);
  static GVariant* OnMenuGetProperty(GDBusConnection* connection,
                                     const gchar* sender,
                                     const gchar* object_path,
                                     const gchar* interface_name,
                                     const gchar* property_name,
                                     GError** error,
                                     gpointer user_data);
  static void OnWatcherOwnerChanged(GDBusConnection* connection,
                                    const gchar* sender_name,
                                    const gchar* object_path,
                                    const gchar* interface_name,
                                    const gchar* signal_name,
                                    GVariant* parameters,
                                    gpointer user_data);

  raw_ptr<TrayIconObserver> observer_ = nullptr;
  std::string guid_;
  std::string bus_name_;
  std::string title_;
  std::string tooltip_;
  int icon_width_ = 0;
  int icon_height_ = 0;
  std::vector<uint8_t> icon_argb_;
  base::WeakPtr<LynxtronMenuModel> context_menu_;
  uint32_t menu_revision_ = 1;
  int32_t next_menu_id_ = 1;
  std::unordered_map<int32_t, DbusMenuEntry> menu_entries_;

  GDBusConnection* connection_ = nullptr;
  GDBusNodeInfo* sni_node_info_ = nullptr;
  GDBusNodeInfo* menu_node_info_ = nullptr;
  guint sni_reg_id_ = 0;
  guint menu_reg_id_ = 0;
  guint bus_name_id_ = 0;
  guint watcher_sub_id_ = 0;

  GtkWidget* popup_menu_ = nullptr;
  GtkWidget* popup_anchor_ = nullptr;

  base::WeakPtrFactory<TrayIconLinux> weak_factory_{this};
};

}  // namespace lynxtron

#endif  // LYNXTRON_SHELL_UI_TRAY_ICON_LINUX_H_
