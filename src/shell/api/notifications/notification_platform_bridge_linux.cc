// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License Version 2.0 that can be found in the
// LICENSE file in the root directory of this source tree.

#include "shell/api/notifications/notification_platform_bridge_linux.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "base/logging.h"
#include "shell/app/application.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"

namespace lynxtron {

namespace {

constexpr char kNotificationsBusName[] = "org.freedesktop.Notifications";
constexpr char kNotificationsObjectPath[] = "/org/freedesktop/Notifications";
constexpr char kNotificationsInterface[] = "org.freedesktop.Notifications";

GVariant* BuildImageDataHint(const gfx::Image& image) {
  if (image.IsEmpty()) return nullptr;
  const SkBitmap* bitmap = image.ToSkBitmap();
  if (!bitmap || bitmap->width() <= 0 || bitmap->height() <= 0 ||
      bitmap->width() > 512 || bitmap->height() > 512) {
    return nullptr;
  }
  const int w = bitmap->width();
  const int h = bitmap->height();
  const int rowstride = w * 4;
  std::vector<uint8_t> pixels(static_cast<size_t>(rowstride) * h);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const SkColor c = bitmap->getColor(x, y);
      uint8_t* p = pixels.data() + (static_cast<size_t>(y) * w + x) * 4;
      p[0] = SkColorGetR(c);
      p[1] = SkColorGetG(c);
      p[2] = SkColorGetB(c);
      p[3] = SkColorGetA(c);
    }
  }
  GBytes* bytes = g_bytes_new(pixels.data(), pixels.size());
  GVariant* data_array = g_variant_new_from_bytes(
      G_VARIANT_TYPE("ay"), bytes, /*trusted=*/TRUE);
  g_bytes_unref(bytes);
  return g_variant_new("(iiibii@ay)", w, h, rowstride, TRUE, 8, 4, data_array);
}

}  // namespace

class LinuxNotification final : public Notification {
 public:
  LinuxNotification(NotificationPlatformBridgeLinux* bridge,
                    NotificationDelegate* delegate,
                    NotificationOptions* options)
      : Notification(delegate, options), bridge_(bridge) {}

  ~LinuxNotification() override { Dismiss(); }

  void Show() override {
    if (!bridge_) {
      if (delegate_) delegate_->NotificationFailed();
      return;
    }
    GDBusConnection* conn = bridge_->EnsureConnection();
    if (!conn) {
      if (delegate_) delegate_->NotificationFailed();
      return;
    }

    std::string app_name;
    if (auto* app = Application::Get()) {
      app_name = app->GetName();
    }
    if (app_name.empty()) app_name = "Lynxtron";

    uint32_t replaces_id = dbus_id_;
    if (replaces_id == 0 && !options_.tag.empty()) {
      replaces_id = bridge_->LookupTagId(options_.tag);
    }

    std::string body = options_.body;
    if (!options_.subtitle.empty()) {
      body = body.empty() ? options_.subtitle
                          : options_.subtitle + "\n" + body;
    }

    GVariantBuilder actions_builder;
    g_variant_builder_init(&actions_builder, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions_builder, "s", "default");
    g_variant_builder_add(&actions_builder, "s", "Activate");
    for (size_t i = 0; i < options_.actions.size(); ++i) {
      const auto& action = options_.actions[i];
      std::string key = "action_" + std::to_string(i);
      const std::string& label =
          action.text.empty() ? action.action : action.text;
      g_variant_builder_add(&actions_builder, "s", key.c_str());
      g_variant_builder_add(&actions_builder, "s", label.c_str());
    }

    GVariantBuilder hints_builder;
    g_variant_builder_init(&hints_builder, G_VARIANT_TYPE("a{sv}"));
    uint8_t urgency = 1;  // normal
    if (options_.urgency == "low") {
      urgency = 0;
    } else if (options_.urgency == "critical") {
      urgency = 2;
    }
    g_variant_builder_add(&hints_builder, "{sv}", "urgency",
                          g_variant_new_byte(urgency));
    if (options_.silent) {
      g_variant_builder_add(&hints_builder, "{sv}", "suppress-sound",
                            g_variant_new_boolean(TRUE));
    }
    if (GVariant* image_data = BuildImageDataHint(options_.icon)) {
      g_variant_builder_add(&hints_builder, "{sv}", "image-data", image_data);
    }

    const int32_t expire_timeout =
        (options_.timeout_type == "never") ? 0 : -1;

    GVariant* params = g_variant_new(
        "(susssasa{sv}i)", app_name.c_str(), replaces_id, "",
        options_.title.c_str(), body.c_str(), &actions_builder, &hints_builder,
        expire_timeout);

    auto* weak_holder = new base::WeakPtr<LinuxNotification>(
        weak_factory_.GetWeakPtr());
    g_dbus_connection_call(
        conn, kNotificationsBusName, kNotificationsObjectPath,
        kNotificationsInterface, "Notify", params, G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE, /*timeout_msec=*/5000, nullptr,
        +[](GObject* source, GAsyncResult* res, gpointer user_data) {
          std::unique_ptr<base::WeakPtr<LinuxNotification>> weak(
              static_cast<base::WeakPtr<LinuxNotification>*>(user_data));
          GError* error = nullptr;
          GVariant* reply = g_dbus_connection_call_finish(
              G_DBUS_CONNECTION(source), res, &error);
          if (error) {
            LOG(WARNING) << "Freedesktop Notify failed: " << error->message;
            g_error_free(error);
            if (*weak && (*weak)->delegate()) {
              (*weak)->delegate()->NotificationFailed();
            }
            return;
          }
          uint32_t id = 0;
          if (reply) {
            g_variant_get(reply, "(u)", &id);
            g_variant_unref(reply);
          }
          if (*weak) {
            (*weak)->OnNotifySucceeded(id);
          }
        },
        weak_holder);
  }

  void Dismiss() override {
    if (dbus_id_ == 0) return;
    const uint32_t id = dbus_id_;
    dbus_id_ = 0;
    if (bridge_) {
      bridge_->UnregisterActive(id, options_.tag);
      if (GDBusConnection* conn = bridge_->EnsureConnection()) {
        g_dbus_connection_call(
            conn, kNotificationsBusName, kNotificationsObjectPath,
            kNotificationsInterface, "CloseNotification",
            g_variant_new("(u)", id), nullptr, G_DBUS_CALL_FLAGS_NONE, 2000,
            nullptr, nullptr, nullptr);
      }
    }
  }

  void OnActionInvoked(const std::string& action_key) {
    if (!delegate_) return;
    if (action_key == "default") {
      delegate_->NotificationClick();
      return;
    }
    constexpr char kPrefix[] = "action_";
    if (action_key.rfind(kPrefix, 0) == 0) {
      char* end = nullptr;
      unsigned long idx =
          std::strtoul(action_key.c_str() + sizeof(kPrefix) - 1, &end, 10);
      if (end && *end == '\0' && idx < options_.actions.size()) {
        delegate_->NotificationAction(static_cast<unsigned>(idx));
      }
    }
  }

  void OnClosedByServer() {
    dbus_id_ = 0;
    if (delegate_) {
      delegate_->NotificationClosed();
    }
  }

 private:
  void OnNotifySucceeded(uint32_t id) {
    if (dbus_id_ != 0 && dbus_id_ != id && bridge_) {
      bridge_->UnregisterActive(dbus_id_, options_.tag);
    }
    dbus_id_ = id;
    if (dbus_id_ != 0 && bridge_) {
      bridge_->RegisterActive(dbus_id_, options_.tag,
                              weak_factory_.GetWeakPtr());
    }
    if (delegate_) {
      delegate_->NotificationDisplayed();
    }
  }

  NotificationPlatformBridgeLinux* bridge_ = nullptr;
  uint32_t dbus_id_ = 0;
  base::WeakPtrFactory<LinuxNotification> weak_factory_{this};
};

NotificationPlatformBridgeLinux::NotificationPlatformBridgeLinux() = default;

NotificationPlatformBridgeLinux::~NotificationPlatformBridgeLinux() {
  if (connection_) {
    if (signal_sub_id_ != 0) {
      g_dbus_connection_signal_unsubscribe(connection_, signal_sub_id_);
      signal_sub_id_ = 0;
    }
    g_clear_object(&connection_);
  }
}

std::unique_ptr<Notification>
NotificationPlatformBridgeLinux::CreateNotification(
    NotificationDelegate* delegate,
    NotificationOptions* options) {
  return std::make_unique<LinuxNotification>(this, delegate, options);
}

GDBusConnection* NotificationPlatformBridgeLinux::EnsureConnection() {
  if (connection_ && !g_dbus_connection_is_closed(connection_)) {
    return connection_;
  }
  if (connection_) {
    if (signal_sub_id_ != 0) {
      g_dbus_connection_signal_unsubscribe(connection_, signal_sub_id_);
      signal_sub_id_ = 0;
    }
    g_clear_object(&connection_);
  }
  GError* error = nullptr;
  connection_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
  if (error) {
    LOG(WARNING) << "Session D-Bus unavailable for notifications: "
                 << error->message;
    g_error_free(error);
    return nullptr;
  }
  if (connection_) {
    signal_sub_id_ = g_dbus_connection_signal_subscribe(
        connection_, kNotificationsBusName, kNotificationsInterface, nullptr,
        kNotificationsObjectPath, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        &NotificationPlatformBridgeLinux::OnDbusSignal, this, nullptr);
  }
  return connection_;
}

uint32_t NotificationPlatformBridgeLinux::LookupTagId(
    const std::string& tag) const {
  auto it = tag_to_id_.find(tag);
  return it == tag_to_id_.end() ? 0 : it->second;
}

void NotificationPlatformBridgeLinux::RegisterActive(
    uint32_t dbus_id,
    const std::string& tag,
    base::WeakPtr<LinuxNotification> notification) {
  active_by_id_[dbus_id] = std::move(notification);
  if (!tag.empty()) {
    tag_to_id_[tag] = dbus_id;
  }
}

void NotificationPlatformBridgeLinux::UnregisterActive(
    uint32_t dbus_id,
    const std::string& tag) {
  active_by_id_.erase(dbus_id);
  if (!tag.empty()) {
    auto it = tag_to_id_.find(tag);
    if (it != tag_to_id_.end() && it->second == dbus_id) {
      tag_to_id_.erase(it);
    }
  }
}

// static
void NotificationPlatformBridgeLinux::OnDbusSignal(
    GDBusConnection*,
    const gchar*,
    const gchar*,
    const gchar*,
    const gchar* signal_name,
    GVariant* parameters,
    gpointer user_data) {
  auto* self = static_cast<NotificationPlatformBridgeLinux*>(user_data);
  if (!self || !signal_name || !parameters) return;
  if (g_strcmp0(signal_name, "ActionInvoked") == 0 &&
      g_variant_is_of_type(parameters, G_VARIANT_TYPE("(us)"))) {
    uint32_t id = 0;
    const gchar* action_key = nullptr;
    g_variant_get(parameters, "(u&s)", &id, &action_key);
    self->HandleActionInvoked(id, action_key ? action_key : "");
  } else if (g_strcmp0(signal_name, "NotificationClosed") == 0 &&
             g_variant_is_of_type(parameters, G_VARIANT_TYPE("(uu)"))) {
    uint32_t id = 0;
    uint32_t reason = 0;
    g_variant_get(parameters, "(uu)", &id, &reason);
    self->HandleNotificationClosed(id);
  }
}

void NotificationPlatformBridgeLinux::HandleActionInvoked(
    uint32_t dbus_id,
    const std::string& action_key) {
  auto it = active_by_id_.find(dbus_id);
  if (it != active_by_id_.end() && it->second) {
    it->second->OnActionInvoked(action_key);
  }
}

void NotificationPlatformBridgeLinux::HandleNotificationClosed(uint32_t dbus_id) {
  auto it = active_by_id_.find(dbus_id);
  if (it == active_by_id_.end()) return;
  auto weak = std::move(it->second);
  active_by_id_.erase(it);
  for (auto tag_it = tag_to_id_.begin(); tag_it != tag_to_id_.end();) {
    if (tag_it->second == dbus_id) {
      tag_it = tag_to_id_.erase(tag_it);
    } else {
      ++tag_it;
    }
  }
  if (weak) {
    weak->OnClosedByServer();
  }
}

}  // namespace lynxtron
