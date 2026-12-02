// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License, Version 2.0.
#include <gio/gio.h>
#include <cstring>
#include <map>
#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "shell/api/api_power_monitor.h"
#include "shell/common/global_thread.h"
namespace lynxtron::api {
namespace {
struct Monitors {
  GDBusProxy* login = nullptr;
  GDBusProxy* power = nullptr;
  PowerMonitor* monitor = nullptr;
};
std::map<const PowerMonitor*, std::shared_ptr<Monitors>>& GetMonitors() {
  static base::NoDestructor<
      std::map<const PowerMonitor*, std::shared_ptr<Monitors>>>
      instance;
  return *instance;
}
void PostEmit(const std::weak_ptr<Monitors>& weak_state, std::string event) {
  auto runner = GlobalThread::GetUIThreadTaskRunner();
  if (!runner) return;
  runner->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](std::weak_ptr<Monitors> weak, std::string name) {
            if (auto state = weak.lock(); state && state->monitor) {
              state->monitor->Emit(name);
            }
          },
          weak_state, std::move(event)));
}
struct Pending {
  std::weak_ptr<Monitors> state;
  bool power;
};
struct SignalContext {
  std::weak_ptr<Monitors> state;
};
void Connect(const std::shared_ptr<Monitors>& state, bool power) {
  auto* pending = new Pending{state, power};
  auto flags = power
                   ? G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START
                   : GDBusProxyFlags(G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START |
                                     G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES);
  g_dbus_proxy_new_for_bus(
      G_BUS_TYPE_SYSTEM, flags, nullptr,
      power ? "org.freedesktop.UPower" : "org.freedesktop.login1",
      power ? "/org/freedesktop/UPower" : "/org/freedesktop/login1",
      power ? "org.freedesktop.UPower" : "org.freedesktop.login1.Manager",
      nullptr,
      +[](GObject*, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Pending> pending(static_cast<Pending*>(data));
        GError* error = nullptr;
        auto* proxy = g_dbus_proxy_new_for_bus_finish(result, &error);
        if (error)
          g_error_free(error);
        if (!proxy)
          return;
        auto state = pending->state.lock();
        if (!state || !state->monitor) {
          g_object_unref(proxy);
          return;
        }
        auto* ctx = new SignalContext{state};
        if (pending->power) {
          state->power = proxy;
          g_signal_connect_data(
              proxy, "g-properties-changed",
              G_CALLBACK(+[](GDBusProxy*, GVariant* changed,
                             const gchar* const*, gpointer data) {
                auto* ctx = static_cast<SignalContext*>(data);
                gboolean battery = FALSE;
                if (changed &&
                    g_variant_lookup(changed, "OnBattery", "b", &battery)) {
                  PostEmit(ctx->state, battery ? "on-battery" : "on-ac");
                }
              }),
              ctx,
              +[](gpointer data, GClosure*) {
                delete static_cast<SignalContext*>(data);
              },
              GConnectFlags(0));
        } else {
          state->login = proxy;
          g_signal_connect_data(
              proxy, "g-signal",
              G_CALLBACK(+[](GDBusProxy*, gchar*, gchar* name, GVariant* args,
                             gpointer data) {
                if (!name || !args ||
                    !g_variant_is_of_type(args, G_VARIANT_TYPE("(b)"))) {
                  return;
                }
                auto* ctx = static_cast<SignalContext*>(data);
                gboolean active = FALSE;
                if (std::strcmp(name, "PrepareForSleep") == 0) {
                  g_variant_get(args, "(b)", &active);
                  PostEmit(ctx->state, active ? "suspend" : "resume");
                } else if (std::strcmp(name, "PrepareForShutdown") == 0) {
                  g_variant_get(args, "(b)", &active);
                  if (active)
                    PostEmit(ctx->state, "shutdown");
                }
              }),
              ctx,
              +[](gpointer data, GClosure*) {
                delete static_cast<SignalContext*>(data);
              },
              GConnectFlags(0));
        }
      },
      pending);
}
}  // namespace
bool LinuxOnBatteryPower(const PowerMonitor* monitor) {
  auto& monitors = GetMonitors();
  auto it = monitors.find(monitor);
  if (it == monitors.end() || !it->second->power)
    return false;
  auto* value =
      g_dbus_proxy_get_cached_property(it->second->power, "OnBattery");
  if (!value)
    return false;
  bool battery = g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN) &&
                 g_variant_get_boolean(value);
  g_variant_unref(value);
  return battery;
}
void PowerMonitor::InitPlatformSpecificMonitors() {
  auto state = std::make_shared<Monitors>();
  state->monitor = this;
  GetMonitors()[this] = state;
  Connect(state, false);
  Connect(state, true);
}
void PowerMonitor::ShutdownPlatformSpecificMonitors() {
  auto& monitors = GetMonitors();
  auto it = monitors.find(this);
  if (it == monitors.end())
    return;
  it->second->monitor = nullptr;
  for (auto* proxy : {it->second->login, it->second->power})
    if (proxy) {
      g_object_unref(proxy);
    }
  monitors.erase(it);
}
}  // namespace lynxtron::api
