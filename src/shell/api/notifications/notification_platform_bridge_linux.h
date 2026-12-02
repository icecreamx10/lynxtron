// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License Version 2.0 that can be found in the
// LICENSE file in the root directory of this source tree.

#ifndef LYNXTRON_SHELL_API_NOTIFICATIONS_NOTIFICATION_PLATFORM_BRIDGE_LINUX_H_
#define LYNXTRON_SHELL_API_NOTIFICATIONS_NOTIFICATION_PLATFORM_BRIDGE_LINUX_H_

#include <gio/gio.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include "base/memory/weak_ptr.h"
#include "shell/api/notifications/platform_notification_service.h"

namespace lynxtron {

class LinuxNotification;

class NotificationPlatformBridgeLinux : public PlatformNotificationService {
 public:
  NotificationPlatformBridgeLinux();
  ~NotificationPlatformBridgeLinux() override;

  std::unique_ptr<Notification> CreateNotification(
      NotificationDelegate* delegate,
      NotificationOptions* options) override;

  GDBusConnection* EnsureConnection();
  uint32_t LookupTagId(const std::string& tag) const;
  void RegisterActive(uint32_t dbus_id,
                      const std::string& tag,
                      base::WeakPtr<LinuxNotification> notification);
  void UnregisterActive(uint32_t dbus_id, const std::string& tag);

 private:
  static void OnDbusSignal(GDBusConnection* connection,
                           const gchar* sender_name,
                           const gchar* object_path,
                           const gchar* interface_name,
                           const gchar* signal_name,
                           GVariant* parameters,
                           gpointer user_data);

  void HandleActionInvoked(uint32_t dbus_id, const std::string& action_key);
  void HandleNotificationClosed(uint32_t dbus_id);

  GDBusConnection* connection_ = nullptr;
  guint signal_sub_id_ = 0;
  std::unordered_map<uint32_t, base::WeakPtr<LinuxNotification>> active_by_id_;
  std::unordered_map<std::string, uint32_t> tag_to_id_;
};

}  // namespace lynxtron

#endif  // LYNXTRON_SHELL_API_NOTIFICATIONS_NOTIFICATION_PLATFORM_BRIDGE_LINUX_H_
