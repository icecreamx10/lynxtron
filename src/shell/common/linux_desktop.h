// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License Version 2.0.
#ifndef LYNXTRON_SHELL_COMMON_LINUX_DESKTOP_H_
#define LYNXTRON_SHELL_COMMON_LINUX_DESKTOP_H_

namespace lynxtron {
class NativeWindow;
class LynxtronMenuModel;
void SetLinuxWindowMenu(NativeWindow* window, LynxtronMenuModel* model);
void ApplyLinuxApplicationMenu(NativeWindow* window);
void RefreshLinuxMenus();
void ShutdownLinuxMenus();
void SetLinuxApplicationMenu(LynxtronMenuModel* model);
void* CreateLinuxMenu(LynxtronMenuModel* model, bool menubar = false);
// GTK is optional for headless Node/windowless applications.
void* GetLinuxContentBox(NativeWindow* window);
void InitializeLinuxDesktop();
bool EnsureLinuxDesktop();
}  // namespace lynxtron
#endif
