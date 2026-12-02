// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License Version 2.0 that can be found in the
// LICENSE file in the root directory of this source tree.

#include "shell/ui/tray_icon_linux.h"

#include <unistd.h>

#include <atomic>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/logging.h"
#include "base/strings/utf_string_conversions.h"
#include "shell/app/native_window.h"
#include "shell/app/window_list.h"
#include "shell/common/linux_desktop.h"
#include "shell/ui/lynxtron_menu_model.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"

namespace lynxtron {

namespace {

std::atomic<uint64_t> g_tray_serial{1};

constexpr char kSniObjectPath[] = "/StatusNotifierItem";
constexpr char kSniInterface[] = "org.kde.StatusNotifierItem";
constexpr char kMenuObjectPath[] = "/MenuBar";
constexpr char kMenuInterface[] = "com.canonical.dbusmenu";
constexpr char kWatcherBusName[] = "org.kde.StatusNotifierWatcher";
constexpr char kWatcherObjectPath[] = "/StatusNotifierWatcher";
constexpr char kWatcherInterface[] = "org.kde.StatusNotifierWatcher";

constexpr char kSniIntrospectionXml[] = R"xml(
<node>
  <interface name='org.kde.StatusNotifierItem'>
    <method name='ContextMenu'>
      <arg name='x' type='i' direction='in'/>
      <arg name='y' type='i' direction='in'/>
    </method>
    <method name='Activate'>
      <arg name='x' type='i' direction='in'/>
      <arg name='y' type='i' direction='in'/>
    </method>
    <method name='SecondaryActivate'>
      <arg name='x' type='i' direction='in'/>
      <arg name='y' type='i' direction='in'/>
    </method>
    <method name='Scroll'>
      <arg name='delta' type='i' direction='in'/>
      <arg name='orientation' type='s' direction='in'/>
    </method>
    <signal name='NewTitle'/>
    <signal name='NewIcon'/>
    <signal name='NewAttentionIcon'/>
    <signal name='NewOverlayIcon'/>
    <signal name='NewToolTip'/>
    <signal name='NewStatus'>
      <arg name='status' type='s'/>
    </signal>
    <property name='Category' type='s' access='read'/>
    <property name='Id' type='s' access='read'/>
    <property name='Title' type='s' access='read'/>
    <property name='Status' type='s' access='read'/>
    <property name='WindowId' type='u' access='read'/>
    <property name='IconName' type='s' access='read'/>
    <property name='IconPixmap' type='a(iiay)' access='read'/>
    <property name='OverlayIconName' type='s' access='read'/>
    <property name='OverlayIconPixmap' type='a(iiay)' access='read'/>
    <property name='AttentionIconName' type='s' access='read'/>
    <property name='AttentionIconPixmap' type='a(iiay)' access='read'/>
    <property name='AttentionMovieName' type='s' access='read'/>
    <property name='ToolTip' type='(sa(iiay)ss)' access='read'/>
    <property name='ItemIsMenu' type='b' access='read'/>
    <property name='Menu' type='o' access='read'/>
  </interface>
</node>
)xml";

constexpr char kMenuIntrospectionXml[] = R"xml(
<node>
  <interface name='com.canonical.dbusmenu'>
    <method name='GetLayout'>
      <arg name='parentId' type='i' direction='in'/>
      <arg name='recursionDepth' type='i' direction='in'/>
      <arg name='propertyNames' type='as' direction='in'/>
      <arg name='revision' type='u' direction='out'/>
      <arg name='layout' type='(ia{sv}av)' direction='out'/>
    </method>
    <method name='GetGroupProperties'>
      <arg name='ids' type='ai' direction='in'/>
      <arg name='propertyNames' type='as' direction='in'/>
      <arg name='properties' type='a(ia{sv})' direction='out'/>
    </method>
    <method name='GetProperty'>
      <arg name='id' type='i' direction='in'/>
      <arg name='name' type='s' direction='in'/>
      <arg name='value' type='v' direction='out'/>
    </method>
    <method name='Event'>
      <arg name='id' type='i' direction='in'/>
      <arg name='eventId' type='s' direction='in'/>
      <arg name='data' type='v' direction='in'/>
      <arg name='timestamp' type='u' direction='in'/>
    </method>
    <method name='EventGroup'>
      <arg name='events' type='a(isvu)' direction='in'/>
      <arg name='idErrors' type='ai' direction='out'/>
    </method>
    <method name='AboutToShow'>
      <arg name='id' type='i' direction='in'/>
      <arg name='needUpdate' type='b' direction='out'/>
    </method>
    <method name='AboutToShowGroup'>
      <arg name='ids' type='ai' direction='in'/>
      <arg name='updatesNeeded' type='ai' direction='out'/>
      <arg name='idErrors' type='ai' direction='out'/>
    </method>
    <signal name='LayoutUpdated'>
      <arg name='revision' type='u'/>
      <arg name='parent' type='i'/>
    </signal>
    <property name='Version' type='u' access='read'/>
    <property name='TextDirection' type='s' access='read'/>
    <property name='Status' type='s' access='read'/>
    <property name='IconThemePath' type='as' access='read'/>
  </interface>
</node>
)xml";

std::optional<size_t> ResolveEntryIndex(LynxtronMenuModel* model,
                                        size_t hint_index,
                                        int command_id) {
  if (!model) return std::nullopt;
  const size_t count = model->GetItemCount();
  if (hint_index < count && model->GetCommandIdAt(hint_index) == command_id) {
    return hint_index;
  }
  for (size_t i = 0; i < count; ++i) {
    if (model->GetCommandIdAt(i) == command_id) {
      return i;
    }
  }
  return std::nullopt;
}

GtkWidget* FindActiveGtkWindow() {
  GtkWidget* fallback = nullptr;
  for (NativeWindow* win : WindowList::GetWindows()) {
    if (!win || win->IsClosed() || win->IsWindowless()) continue;
    auto* widget = GTK_WIDGET(win->GetNativeWindowHandle());
    if (!widget || !GTK_IS_WINDOW(widget)) continue;
    if (gtk_widget_get_mapped(widget)) {
      if (gtk_window_is_active(GTK_WINDOW(widget))) return widget;
      if (!fallback) fallback = widget;
    }
  }
  return fallback;
}

}  // namespace

TrayIconLinux::TrayIconLinux(TrayIconObserver* observer,
                             const std::string& guid)
    : observer_(observer) {
  const uint64_t serial = g_tray_serial.fetch_add(1, std::memory_order_relaxed);
  guid_ = guid.empty()
              ? "lynxtron-tray-" + std::to_string(getpid()) + "-" +
                    std::to_string(serial)
              : guid;
  bus_name_ = "org.kde.StatusNotifierItem-" + std::to_string(getpid()) + "-" +
              std::to_string(serial);
  InitDbus();
}

TrayIconLinux::~TrayIconLinux() {
  CloseContextMenu();
  if (bus_name_id_ != 0) {
    g_bus_unown_name(bus_name_id_);
    bus_name_id_ = 0;
  }
  if (connection_) {
    if (watcher_sub_id_ != 0) {
      g_dbus_connection_signal_unsubscribe(connection_, watcher_sub_id_);
      watcher_sub_id_ = 0;
    }
    if (sni_reg_id_ != 0) {
      g_dbus_connection_unregister_object(connection_, sni_reg_id_);
      sni_reg_id_ = 0;
    }
    if (menu_reg_id_ != 0) {
      g_dbus_connection_unregister_object(connection_, menu_reg_id_);
      menu_reg_id_ = 0;
    }
    g_clear_object(&connection_);
  }
  g_clear_pointer(&sni_node_info_, g_dbus_node_info_unref);
  g_clear_pointer(&menu_node_info_, g_dbus_node_info_unref);
}

void TrayIconLinux::InitDbus() {
  GError* error = nullptr;
  connection_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (error) {
    LOG(WARNING) << "Session D-Bus unavailable for Tray: " << error->message;
    g_error_free(error);
    return;
  }
  sni_node_info_ = g_dbus_node_info_new_for_xml(kSniIntrospectionXml, &error);
  if (error) {
    LOG(ERROR) << "Failed to parse SNI XML: " << error->message;
    g_error_free(error);
    return;
  }
  menu_node_info_ = g_dbus_node_info_new_for_xml(kMenuIntrospectionXml, &error);
  if (error) {
    LOG(ERROR) << "Failed to parse DBusMenu XML: " << error->message;
    g_error_free(error);
    return;
  }

  static const GDBusInterfaceVTable sni_vtable = {
      &TrayIconLinux::OnSniMethodCall,
      &TrayIconLinux::OnSniGetProperty,
      nullptr,
  };
  sni_reg_id_ = g_dbus_connection_register_object(
      connection_, kSniObjectPath, sni_node_info_->interfaces[0], &sni_vtable,
      this, nullptr, &error);
  if (error) {
    LOG(WARNING) << "Failed to register StatusNotifierItem: " << error->message;
    g_error_free(error);
  }

  static const GDBusInterfaceVTable menu_vtable = {
      &TrayIconLinux::OnMenuMethodCall,
      &TrayIconLinux::OnMenuGetProperty,
      nullptr,
  };
  menu_reg_id_ = g_dbus_connection_register_object(
      connection_, kMenuObjectPath, menu_node_info_->interfaces[0],
      &menu_vtable, this, nullptr, &error);
  if (error) {
    LOG(WARNING) << "Failed to register DBusMenu: " << error->message;
    g_error_free(error);
  }

  watcher_sub_id_ = g_dbus_connection_signal_subscribe(
      connection_, "org.freedesktop.DBus", "org.freedesktop.DBus",
      "NameOwnerChanged", "/org/freedesktop/DBus", kWatcherBusName,
      G_DBUS_SIGNAL_FLAGS_NONE, &TrayIconLinux::OnWatcherOwnerChanged, this,
      nullptr);

  auto* weak_holder = new base::WeakPtr<TrayIconLinux>(
      weak_factory_.GetWeakPtr());
  bus_name_id_ = g_bus_own_name_on_connection(
      connection_, bus_name_.c_str(), G_BUS_NAME_OWNER_FLAGS_NONE,
      +[](GDBusConnection*, const gchar*, gpointer user_data) {
        auto* weak = static_cast<base::WeakPtr<TrayIconLinux>*>(user_data);
        if (weak && *weak) {
          (*weak)->RegisterWithWatcher();
        }
      },
      nullptr, weak_holder,
      +[](gpointer user_data) {
        delete static_cast<base::WeakPtr<TrayIconLinux>*>(user_data);
      });
}

void TrayIconLinux::RegisterWithWatcher() {
  if (!connection_ || g_dbus_connection_is_closed(connection_)) return;
  g_dbus_connection_call(
      connection_, kWatcherBusName, kWatcherObjectPath, kWatcherInterface,
      "RegisterStatusNotifierItem", g_variant_new("(s)", bus_name_.c_str()),
      nullptr, G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr, nullptr);
}

void TrayIconLinux::EmitSniSignal(const char* signal_name, GVariant* params) {
  if (!connection_ || sni_reg_id_ == 0 ||
      g_dbus_connection_is_closed(connection_)) {
    if (params) g_variant_unref(g_variant_ref_sink(params));
    return;
  }
  g_dbus_connection_emit_signal(connection_, nullptr, kSniObjectPath,
                                kSniInterface, signal_name, params, nullptr);
}

void TrayIconLinux::EmitMenuLayoutUpdated() {
  ++menu_revision_;
  if (!connection_ || menu_reg_id_ == 0 ||
      g_dbus_connection_is_closed(connection_)) {
    return;
  }
  g_dbus_connection_emit_signal(
      connection_, nullptr, kMenuObjectPath, kMenuInterface, "LayoutUpdated",
      g_variant_new("(ui)", menu_revision_, 0), nullptr);
}

void TrayIconLinux::SetImage(const gfx::Image& image) {
  icon_width_ = 0;
  icon_height_ = 0;
  icon_argb_.clear();
  if (!image.IsEmpty()) {
    const SkBitmap* bitmap = image.ToSkBitmap();
    if (bitmap && bitmap->width() > 0 && bitmap->height() > 0 &&
        bitmap->width() <= 512 && bitmap->height() <= 512) {
      icon_width_ = bitmap->width();
      icon_height_ = bitmap->height();
      icon_argb_.resize(static_cast<size_t>(icon_width_) * icon_height_ * 4);
      // StatusNotifierItem IconPixmap uses network byte order (big-endian ARGB).
      for (int y = 0; y < icon_height_; ++y) {
        for (int x = 0; x < icon_width_; ++x) {
          const SkColor c = bitmap->getColor(x, y);
          uint8_t* p = icon_argb_.data() +
                       (static_cast<size_t>(y) * icon_width_ + x) * 4;
          p[0] = SkColorGetA(c);
          p[1] = SkColorGetR(c);
          p[2] = SkColorGetG(c);
          p[3] = SkColorGetB(c);
        }
      }
    }
  }
  EmitSniSignal("NewIcon");
}

void TrayIconLinux::SetPressedImage(const gfx::Image&) {}

void TrayIconLinux::SetToolTip(const std::string& tool_tip) {
  tooltip_ = tool_tip;
  EmitSniSignal("NewToolTip");
}

void TrayIconLinux::SetTitle(const std::string& title, const std::string&) {
  title_ = title;
  EmitSniSignal("NewTitle");
}

std::string TrayIconLinux::GetTitle() const { return title_; }

void TrayIconLinux::SetContextMenu(LynxtronMenuModel* menu) {
  context_menu_ = menu ? menu->GetWeakPtr() : nullptr;
  RebuildMenuIndexMap();
  EmitMenuLayoutUpdated();
}

void TrayIconLinux::PopUpContextMenu(LynxtronMenuModel* menu,
                                     const TrayPoint& position) {
  CloseContextMenu();
  LynxtronMenuModel* target_menu = menu ? menu : context_menu_.get();
  if (!target_menu || !EnsureLinuxDesktop()) return;
  GtkWidget* parent = FindActiveGtkWindow();
  if (!parent) return;
  GtkWidget* popover = GTK_WIDGET(CreateLinuxMenu(target_menu, false));
  if (!popover) return;
  gtk_widget_set_parent(popover, parent);
  if (position.x > 0 || position.y > 0) {
    GdkRectangle rect{position.x, position.y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);
  }
  popup_menu_ = popover;
  popup_anchor_ = parent;
  g_signal_connect(
      popover, "closed",
      G_CALLBACK(+[](GtkPopover* self, gpointer user_data) {
        auto* tray = static_cast<TrayIconLinux*>(user_data);
        if (tray->popup_menu_ == GTK_WIDGET(self)) {
          tray->popup_menu_ = nullptr;
          tray->popup_anchor_ = nullptr;
        }
        gtk_widget_unparent(GTK_WIDGET(self));
      }),
      this);
  g_signal_connect(
      parent, "destroy",
      G_CALLBACK(+[](GtkWidget*, gpointer user_data) {
        static_cast<TrayIconLinux*>(user_data)->CloseContextMenu();
      }),
      this);
  gtk_popover_popup(GTK_POPOVER(popover));
}

void TrayIconLinux::CloseContextMenu() {
  if (popup_anchor_) {
    g_signal_handlers_disconnect_by_data(popup_anchor_, this);
    popup_anchor_ = nullptr;
  }
  if (popup_menu_) {
    GtkWidget* popover = popup_menu_;
    popup_menu_ = nullptr;
    g_signal_handlers_disconnect_by_data(popover, this);
    gtk_popover_popdown(GTK_POPOVER(popover));
    if (gtk_widget_get_parent(popover)) {
      gtk_widget_unparent(popover);
    }
  }
}

TrayBounds TrayIconLinux::GetBounds() const { return TrayBounds{}; }

std::string TrayIconLinux::GetGUID() const { return guid_; }

GVariant* TrayIconLinux::BuildIconPixmapVariant() const {
  GVariantBuilder builder;
  g_variant_builder_init(&builder, G_VARIANT_TYPE("a(iiay)"));
  if (icon_width_ > 0 && icon_height_ > 0 && !icon_argb_.empty()) {
    GBytes* bytes = g_bytes_new(icon_argb_.data(), icon_argb_.size());
    GVariant* pixels =
        g_variant_new_from_bytes(G_VARIANT_TYPE("ay"), bytes, TRUE);
    g_bytes_unref(bytes);
    g_variant_builder_add(&builder, "(ii@ay)", icon_width_, icon_height_,
                          pixels);
  }
  return g_variant_builder_end(&builder);
}

void TrayIconLinux::RebuildMenuIndexMap() {
  menu_entries_.clear();
  next_menu_id_ = 1;
  if (context_menu_) {
    IndexMenuModel(context_menu_.get());
  }
}

void TrayIconLinux::IndexMenuModel(LynxtronMenuModel* model) {
  if (!model) return;
  for (size_t i = 0; i < model->GetItemCount(); ++i) {
    const int32_t id = next_menu_id_++;
    menu_entries_[id] =
        DbusMenuEntry{model->GetWeakPtr(), i, model->GetCommandIdAt(i)};
    if (model->GetTypeAt(i) == LynxtronMenuModel::TYPE_SUBMENU) {
      IndexMenuModel(model->GetSubmenuModelAt(i));
    }
  }
}

GVariant* TrayIconLinux::BuildMenuItemProps(LynxtronMenuModel* model,
                                            size_t index) const {
  GVariantBuilder props;
  g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
  if (!model || index >= model->GetItemCount()) {
    return g_variant_builder_end(&props);
  }
  const auto type = model->GetTypeAt(index);
  if (type == LynxtronMenuModel::TYPE_SEPARATOR) {
    g_variant_builder_add(&props, "{sv}", "type",
                          g_variant_new_string("separator"));
    g_variant_builder_add(&props, "{sv}", "visible",
                          g_variant_new_boolean(model->IsVisibleAt(index)));
    return g_variant_builder_end(&props);
  }
  const std::string label = base::UTF16ToUTF8(model->GetLabelAt(index));
  g_variant_builder_add(&props, "{sv}", "label",
                        g_variant_new_string(label.c_str()));
  g_variant_builder_add(&props, "{sv}", "enabled",
                        g_variant_new_boolean(model->IsEnabledAt(index)));
  g_variant_builder_add(&props, "{sv}", "visible",
                        g_variant_new_boolean(model->IsVisibleAt(index)));
  if (type == LynxtronMenuModel::TYPE_SUBMENU) {
    g_variant_builder_add(&props, "{sv}", "children-display",
                          g_variant_new_string("submenu"));
  } else if (type == LynxtronMenuModel::TYPE_CHECK) {
    g_variant_builder_add(&props, "{sv}", "toggle-type",
                          g_variant_new_string("checkmark"));
    g_variant_builder_add(
        &props, "{sv}", "toggle-state",
        g_variant_new_int32(model->IsItemCheckedAt(index) ? 1 : 0));
  } else if (type == LynxtronMenuModel::TYPE_RADIO) {
    g_variant_builder_add(&props, "{sv}", "toggle-type",
                          g_variant_new_string("radio"));
    g_variant_builder_add(
        &props, "{sv}", "toggle-state",
        g_variant_new_int32(model->IsItemCheckedAt(index) ? 1 : 0));
  }
  return g_variant_builder_end(&props);
}

GVariant* TrayIconLinux::BuildMenuModelChildren(LynxtronMenuModel* model,
                                                int32_t depth_remaining,
                                                bool populate_map) {
  GVariantBuilder children;
  g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
  if (!model || depth_remaining == 0) {
    return g_variant_builder_end(&children);
  }
  const int32_t next_depth =
      depth_remaining < 0 ? -1 : depth_remaining - 1;
  for (size_t i = 0; i < model->GetItemCount(); ++i) {
    int32_t id = 0;
    if (populate_map) {
      id = next_menu_id_++;
      menu_entries_[id] =
          DbusMenuEntry{model->GetWeakPtr(), i, model->GetCommandIdAt(i)};
    } else {
      // Look up existing id for this model/index if available.
      for (const auto& [entry_id, entry] : menu_entries_) {
        if (entry.model.get() == model && entry.index == i) {
          id = entry_id;
          break;
        }
      }
      if (id == 0) {
        id = next_menu_id_++;
        menu_entries_[id] =
            DbusMenuEntry{model->GetWeakPtr(), i, model->GetCommandIdAt(i)};
      }
    }
    GVariant* props = BuildMenuItemProps(model, i);
    GVariant* sub_children = nullptr;
    if (model->GetTypeAt(i) == LynxtronMenuModel::TYPE_SUBMENU) {
      sub_children = BuildMenuModelChildren(model->GetSubmenuModelAt(i),
                                            next_depth, populate_map);
    } else {
      GVariantBuilder empty;
      g_variant_builder_init(&empty, G_VARIANT_TYPE("av"));
      sub_children = g_variant_builder_end(&empty);
    }
    GVariant* item = g_variant_new("(i@a{sv}@av)", id, props, sub_children);
    g_variant_builder_add(&children, "v", item);
  }
  return g_variant_builder_end(&children);
}

GVariant* TrayIconLinux::BuildMenuLayoutNode(int32_t parent_id,
                                             int32_t recursion_depth) {
  if (parent_id == 0) {
    menu_entries_.clear();
    next_menu_id_ = 1;
    GVariantBuilder props;
    g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&props, "{sv}", "children-display",
                          g_variant_new_string("submenu"));
    GVariant* children = BuildMenuModelChildren(
        context_menu_.get(), recursion_depth, /*populate_map=*/true);
    return g_variant_new("(i@a{sv}@av)", 0, g_variant_builder_end(&props),
                         children);
  }
  auto it = menu_entries_.find(parent_id);
  if (it != menu_entries_.end() && it->second.model) {
    auto resolved = ResolveEntryIndex(it->second.model.get(), it->second.index,
                                      it->second.command_id);
    if (resolved) {
      GVariant* props =
          BuildMenuItemProps(it->second.model.get(), *resolved);
      GVariant* children = nullptr;
      if (it->second.model->GetTypeAt(*resolved) ==
          LynxtronMenuModel::TYPE_SUBMENU) {
        children = BuildMenuModelChildren(
            it->second.model->GetSubmenuModelAt(*resolved), recursion_depth,
            /*populate_map=*/false);
      } else {
        GVariantBuilder empty;
        g_variant_builder_init(&empty, G_VARIANT_TYPE("av"));
        children = g_variant_builder_end(&empty);
      }
      return g_variant_new("(i@a{sv}@av)", parent_id, props, children);
    }
  }
  GVariantBuilder empty_props;
  g_variant_builder_init(&empty_props, G_VARIANT_TYPE("a{sv}"));
  GVariantBuilder empty_children;
  g_variant_builder_init(&empty_children, G_VARIANT_TYPE("av"));
  return g_variant_new("(i@a{sv}@av)", parent_id,
                       g_variant_builder_end(&empty_props),
                       g_variant_builder_end(&empty_children));
}

void TrayIconLinux::ActivateMenuItem(int32_t id) {
  auto it = menu_entries_.find(id);
  if (it == menu_entries_.end() || !it->second.model) return;
  auto resolved = ResolveEntryIndex(it->second.model.get(), it->second.index,
                                    it->second.command_id);
  if (!resolved) return;
  if (!it->second.model->IsEnabledAt(*resolved)) return;
  it->second.model->ActivatedAt(*resolved, 0);
  EmitMenuLayoutUpdated();
}

// static
void TrayIconLinux::OnSniMethodCall(GDBusConnection*,
                                    const gchar*,
                                    const gchar*,
                                    const gchar*,
                                    const gchar* method_name,
                                    GVariant* parameters,
                                    GDBusMethodInvocation* invocation,
                                    gpointer user_data) {
  auto* self = static_cast<TrayIconLinux*>(user_data);
  if (g_strcmp0(method_name, "Activate") == 0) {
    int32_t x = 0, y = 0;
    g_variant_get(parameters, "(ii)", &x, &y);
    if (self->observer_) {
      self->observer_->OnClick(self->GetBounds(), TrayPoint{x, y});
    }
  } else if (g_strcmp0(method_name, "SecondaryActivate") == 0) {
    if (self->observer_) {
      self->observer_->OnMiddleClick(self->GetBounds());
    }
  } else if (g_strcmp0(method_name, "ContextMenu") == 0) {
    int32_t x = 0, y = 0;
    g_variant_get(parameters, "(ii)", &x, &y);
    if (self->observer_) {
      self->observer_->OnRightClick(self->GetBounds());
    }
    if (self->context_menu_) {
      self->PopUpContextMenu(self->context_menu_.get(), TrayPoint{x, y});
    }
  }
  g_dbus_method_invocation_return_value(invocation, nullptr);
}

// static
GVariant* TrayIconLinux::OnSniGetProperty(GDBusConnection*,
                                          const gchar*,
                                          const gchar*,
                                          const gchar*,
                                          const gchar* property_name,
                                          GError**,
                                          gpointer user_data) {
  auto* self = static_cast<TrayIconLinux*>(user_data);
  if (g_strcmp0(property_name, "Category") == 0) {
    return g_variant_new_string("ApplicationStatus");
  }
  if (g_strcmp0(property_name, "Id") == 0) {
    return g_variant_new_string(self->guid_.c_str());
  }
  if (g_strcmp0(property_name, "Title") == 0) {
    return g_variant_new_string(self->title_.c_str());
  }
  if (g_strcmp0(property_name, "Status") == 0) {
    return g_variant_new_string("Active");
  }
  if (g_strcmp0(property_name, "WindowId") == 0) {
    return g_variant_new_uint32(0);
  }
  if (g_strcmp0(property_name, "IconName") == 0 ||
      g_strcmp0(property_name, "OverlayIconName") == 0 ||
      g_strcmp0(property_name, "AttentionIconName") == 0 ||
      g_strcmp0(property_name, "AttentionMovieName") == 0) {
    return g_variant_new_string("");
  }
  if (g_strcmp0(property_name, "IconPixmap") == 0) {
    return self->BuildIconPixmapVariant();
  }
  if (g_strcmp0(property_name, "OverlayIconPixmap") == 0 ||
      g_strcmp0(property_name, "AttentionIconPixmap") == 0) {
    GVariantBuilder empty;
    g_variant_builder_init(&empty, G_VARIANT_TYPE("a(iiay)"));
    return g_variant_builder_end(&empty);
  }
  if (g_strcmp0(property_name, "ToolTip") == 0) {
    GVariantBuilder empty_pix;
    g_variant_builder_init(&empty_pix, G_VARIANT_TYPE("a(iiay)"));
    return g_variant_new("(s@a(iiay)ss)", "",
                         g_variant_builder_end(&empty_pix),
                         self->tooltip_.c_str(), "");
  }
  if (g_strcmp0(property_name, "ItemIsMenu") == 0) {
    return g_variant_new_boolean(FALSE);
  }
  if (g_strcmp0(property_name, "Menu") == 0) {
    return g_variant_new_object_path(kMenuObjectPath);
  }
  return nullptr;
}

// static
void TrayIconLinux::OnMenuMethodCall(GDBusConnection*,
                                     const gchar*,
                                     const gchar*,
                                     const gchar*,
                                     const gchar* method_name,
                                     GVariant* parameters,
                                     GDBusMethodInvocation* invocation,
                                     gpointer user_data) {
  auto* self = static_cast<TrayIconLinux*>(user_data);
  if (g_strcmp0(method_name, "GetLayout") == 0) {
    int32_t parent_id = 0;
    int32_t recursion_depth = -1;
    GVariant* prop_names = nullptr;
    g_variant_get(parameters, "(ii@as)", &parent_id, &recursion_depth,
                  &prop_names);
    if (prop_names) g_variant_unref(prop_names);
    GVariant* layout = self->BuildMenuLayoutNode(parent_id, recursion_depth);
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(u@(ia{sv}av))", self->menu_revision_,
                                  layout));
    return;
  }
  if (g_strcmp0(method_name, "GetGroupProperties") == 0) {
    GVariant* ids_var = nullptr;
    GVariant* prop_names = nullptr;
    g_variant_get(parameters, "(@ai@as)", &ids_var, &prop_names);
    GVariantBuilder result;
    g_variant_builder_init(&result, G_VARIANT_TYPE("a(ia{sv})"));
    if (ids_var) {
      GVariantIter iter;
      g_variant_iter_init(&iter, ids_var);
      int32_t id = 0;
      while (g_variant_iter_next(&iter, "i", &id)) {
        auto it = self->menu_entries_.find(id);
        if (it != self->menu_entries_.end() && it->second.model) {
          if (auto resolved = ResolveEntryIndex(it->second.model.get(),
                                                it->second.index,
                                                it->second.command_id)) {
            g_variant_builder_add(
                &result, "(i@a{sv})", id,
                self->BuildMenuItemProps(it->second.model.get(), *resolved));
          }
        }
      }
      g_variant_unref(ids_var);
    }
    if (prop_names) g_variant_unref(prop_names);
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(@a(ia{sv}))", g_variant_builder_end(&result)));
    return;
  }
  if (g_strcmp0(method_name, "GetProperty") == 0) {
    int32_t id = 0;
    const gchar* name = nullptr;
    g_variant_get(parameters, "(i&s)", &id, &name);
    GVariant* value = nullptr;
    auto it = self->menu_entries_.find(id);
    if (it != self->menu_entries_.end() && it->second.model) {
      if (auto resolved = ResolveEntryIndex(it->second.model.get(),
                                            it->second.index,
                                            it->second.command_id)) {
        GVariant* props = g_variant_ref_sink(
            self->BuildMenuItemProps(it->second.model.get(), *resolved));
        if (name) {
          value = g_variant_lookup_value(props, name, nullptr);
        }
        g_variant_unref(props);
      }
    }
    if (!value) {
      value = g_variant_ref_sink(g_variant_new_string(""));
    }
    g_dbus_method_invocation_return_value(invocation,
                                          g_variant_new("(v)", value));
    g_variant_unref(value);
    return;
  }
  if (g_strcmp0(method_name, "Event") == 0) {
    int32_t id = 0;
    const gchar* event_id = nullptr;
    GVariant* data = nullptr;
    uint32_t timestamp = 0;
    g_variant_get(parameters, "(i&svu)", &id, &event_id, &data, &timestamp);
    if (data) g_variant_unref(data);
    if (event_id && g_strcmp0(event_id, "clicked") == 0) {
      self->ActivateMenuItem(id);
    }
    g_dbus_method_invocation_return_value(invocation, nullptr);
    return;
  }
  if (g_strcmp0(method_name, "EventGroup") == 0) {
    GVariant* events = nullptr;
    g_variant_get(parameters, "(@a(isvu))", &events);
    if (events) {
      GVariantIter iter;
      g_variant_iter_init(&iter, events);
      int32_t id = 0;
      const gchar* event_id = nullptr;
      GVariant* data = nullptr;
      uint32_t timestamp = 0;
      while (g_variant_iter_next(&iter, "(i&svu)", &id, &event_id, &data,
                                 &timestamp)) {
        if (data) g_variant_unref(data);
        if (event_id && g_strcmp0(event_id, "clicked") == 0) {
          self->ActivateMenuItem(id);
        }
      }
      g_variant_unref(events);
    }
    GVariantBuilder empty;
    g_variant_builder_init(&empty, G_VARIANT_TYPE("ai"));
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(@ai)", g_variant_builder_end(&empty)));
    return;
  }
  if (g_strcmp0(method_name, "AboutToShow") == 0) {
    g_dbus_method_invocation_return_value(invocation,
                                          g_variant_new("(b)", FALSE));
    return;
  }
  if (g_strcmp0(method_name, "AboutToShowGroup") == 0) {
    GVariantBuilder empty1;
    g_variant_builder_init(&empty1, G_VARIANT_TYPE("ai"));
    GVariantBuilder empty2;
    g_variant_builder_init(&empty2, G_VARIANT_TYPE("ai"));
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(@ai@ai)", g_variant_builder_end(&empty1),
                                  g_variant_builder_end(&empty2)));
    return;
  }
  g_dbus_method_invocation_return_value(invocation, nullptr);
}

// static
GVariant* TrayIconLinux::OnMenuGetProperty(GDBusConnection*,
                                           const gchar*,
                                           const gchar*,
                                           const gchar*,
                                           const gchar* property_name,
                                           GError**,
                                           gpointer) {
  if (g_strcmp0(property_name, "Version") == 0) {
    return g_variant_new_uint32(3);
  }
  if (g_strcmp0(property_name, "TextDirection") == 0) {
    return g_variant_new_string("ltr");
  }
  if (g_strcmp0(property_name, "Status") == 0) {
    return g_variant_new_string("normal");
  }
  if (g_strcmp0(property_name, "IconThemePath") == 0) {
    GVariantBuilder empty;
    g_variant_builder_init(&empty, G_VARIANT_TYPE("as"));
    return g_variant_builder_end(&empty);
  }
  return nullptr;
}

// static
void TrayIconLinux::OnWatcherOwnerChanged(GDBusConnection*,
                                          const gchar*,
                                          const gchar*,
                                          const gchar*,
                                          const gchar*,
                                          GVariant* parameters,
                                          gpointer user_data) {
  auto* self = static_cast<TrayIconLinux*>(user_data);
  if (!self || !parameters) return;
  const gchar* name = nullptr;
  const gchar* old_owner = nullptr;
  const gchar* new_owner = nullptr;
  g_variant_get(parameters, "(&s&s&s)", &name, &old_owner, &new_owner);
  if (new_owner && *new_owner) {
    self->RegisterWithWatcher();
  }
}

}  // namespace lynxtron
