// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License, Version 2.0.
#ifndef SHELL_COMMON_GTK4_DIALOG_PRESENTATION_H_
#define SHELL_COMMON_GTK4_DIALOG_PRESENTATION_H_

#include <gtk/gtk.h>

namespace lynxtron {
namespace gtk_dialog_detail {
// GTK can mark a newly presented parent mapped before its first Wayland
// configure/allocation. Exporting it to a portal at that point can position the
// chooser relative to an unconfigured 1x1 surface. Keep this wait on GTK's frame
// clock, with cancellation tied to the dialog's existing response contract.
struct PendingPresentation {
  GObject* dialog;
  void (*present)(GObject*);
  GWeakRef parent;
  GdkFrameClock* clock;
  gulong handler = 0;
  gulong response_handler = 0;

  PendingPresentation(GObject* dialog, GtkWindow* parent,
                      void (*present)(GObject*), GdkFrameClock* clock)
      : dialog(dialog), present(present),
        clock(GDK_FRAME_CLOCK(g_object_ref(clock))) {
    g_weak_ref_init(&this->parent, parent);
  }
  ~PendingPresentation() {
    Cancel();
    g_weak_ref_clear(&parent);
  }
  void Cancel() {
    if (response_handler && dialog) {
      g_signal_handler_disconnect(dialog, response_handler);
      response_handler = 0;
    }
    if (handler && clock) {
      g_signal_handler_disconnect(clock, handler);
      handler = 0;
    }
    g_clear_object(&clock);
  }
  static void AfterPaint(GdkFrameClock* clock, gpointer data) {
    auto* pending = static_cast<PendingPresentation*>(data);
    auto* parent = GTK_WIDGET(g_weak_ref_get(&pending->parent));
    if (!parent) {
      pending->Cancel();
      return;
    }
    bool ready = gtk_widget_get_mapped(parent) &&
                 gtk_widget_get_width(parent) > 0 &&
                 gtk_widget_get_height(parent) > 0;
    g_object_unref(parent);
    if (!ready) {
      gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
      return;
    }
    // Present can synchronously emit a response and destroy the dialog.
    auto* dialog = G_OBJECT(g_object_ref(pending->dialog));
    auto present = pending->present;
    pending->Cancel();
    present(dialog);
    g_object_unref(dialog);
  }
};
}  // namespace gtk_dialog_detail

inline void PresentGtkDialogWhenParentReady(GObject* dialog, GtkWindow* parent,
                                            void (*present)(GObject*)) {
  auto* widget = parent ? GTK_WIDGET(parent) : nullptr;
  auto* clock = widget ? gtk_widget_get_frame_clock(widget) : nullptr;
  if (!widget || !gtk_widget_get_mapped(widget) || !clock ||
      (gdk_frame_clock_get_frame_counter(clock) >= 0 &&
       gtk_widget_get_width(widget) > 0 && gtk_widget_get_height(widget) > 0)) {
    present(dialog);
    return;
  }
  constexpr const char* key = "lynxtron-pending-dialog-presentation";
  auto* pending = new gtk_dialog_detail::PendingPresentation(
      dialog, parent, present, clock);
  g_object_set_data_full(dialog, key, pending, +[](gpointer data) {
    delete static_cast<gtk_dialog_detail::PendingPresentation*>(data);
  });
  pending->response_handler = g_signal_connect(
      dialog, "response",
      G_CALLBACK(+[](GObject*, int, gpointer data) {
        static_cast<gtk_dialog_detail::PendingPresentation*>(data)->Cancel();
      }),
      pending);
  g_signal_connect_object(
      parent, "unmap", G_CALLBACK(+[](GtkWidget*, gpointer dialog) {
        auto* pending = static_cast<gtk_dialog_detail::PendingPresentation*>(
            g_object_get_data(G_OBJECT(dialog),
                              "lynxtron-pending-dialog-presentation"));
        if (pending && pending->clock)
          g_signal_emit_by_name(dialog, "response", GTK_RESPONSE_CANCEL);
      }),
      dialog, GConnectFlags(0));
  pending->handler = g_signal_connect(
      clock, "after-paint",
      G_CALLBACK(gtk_dialog_detail::PendingPresentation::AfterPaint), pending);
  gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_AFTER_PAINT);
}
}  // namespace lynxtron
#endif  // SHELL_COMMON_GTK4_DIALOG_PRESENTATION_H_
