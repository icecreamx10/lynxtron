// Copyright 2026 The Lynxtron Authors. All rights reserved.
// Licensed under the Apache License, Version 2.0.
#ifndef SHELL_COMMON_GTK4_MESSAGE_DIALOG_LAYOUT_H_
#define SHELL_COMMON_GTK4_MESSAGE_DIALOG_LAYOUT_H_

#include <gtk/gtk.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace lynxtron {
namespace gtk_message_dialog_layout {

struct LabelBudget {
  GtkLabel* label;  // Owned by the dialog, whose frame callback owns this state.
  int width;
  int original_max_chars;
  double original_char_width;
};
struct State {
  std::vector<LabelBudget> labels;
  guint tick = 0;
  bool initialized = false;
};
inline constexpr char kState[] = "lynxtron-message-font-layout";

inline double CharWidth(GtkLabel* label) {
  auto* metrics = pango_context_get_metrics(
      gtk_widget_get_pango_context(GTK_WIDGET(label)), nullptr, nullptr);
  const double width = static_cast<double>(
                           pango_font_metrics_get_approximate_char_width(metrics)) /
                       PANGO_SCALE;
  pango_font_metrics_unref(metrics);
  return width;
}

inline void Collect(GtkWidget* widget, State* state, const char* title = nullptr) {
  if (GTK_IS_LABEL(widget)) {
    auto* label = GTK_LABEL(widget);
    if (gtk_widget_get_width(widget) > 0 && *gtk_label_get_text(label) &&
        (!title || g_strcmp0(gtk_label_get_text(label), title) == 0)) {
      state->labels.push_back({label, gtk_widget_get_width(widget),
                               gtk_label_get_max_width_chars(label),
                               CharWidth(label)});
      // The native header title must wrap as well as the message. Keep the full
      // text, accessible name, native font and native Pango layout.
      gtk_label_set_wrap(label, TRUE);
      gtk_label_set_wrap_mode(label, PANGO_WRAP_WORD_CHAR);
      gtk_label_set_single_line_mode(label, FALSE);
      gtk_label_set_ellipsize(label, PANGO_ELLIPSIZE_NONE);
    }
  }
  for (auto* child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child))
    Collect(child, state, title);
}

// Prepare unusually large initial content before GTK's first size negotiation.
// Keep the existing native title subtree and message labels, moving them into a
// native viewport. Responses remain outside, so long text cannot push buttons
// off screen. Ordinary dialogs keep GTK's original hierarchy and sizing.
inline void PrepareBoundedLabels(GtkWidget* widget, int width) {
  if (GTK_IS_LABEL(widget)) {
    auto* label = GTK_LABEL(widget);
    const double advance = CharWidth(label);
    gtk_label_set_wrap(label, TRUE);
    gtk_label_set_wrap_mode(label, PANGO_WRAP_WORD_CHAR);
    gtk_label_set_single_line_mode(label, FALSE);
    gtk_label_set_ellipsize(label, PANGO_ELLIPSIZE_NONE);
    gtk_label_set_width_chars(label, 1);
    if (advance > 0)
      gtk_label_set_max_width_chars(
          label, std::max(1, static_cast<int>(std::floor(width / advance))));
  }
  for (auto* child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child))
    PrepareBoundedLabels(child, width);
}

// Resolve only buttons registered with GtkDialog's public response API. Keep
// the actual response widgets and their signal/default/focus associations.
inline GtkWidget* ResponseArea(GtkWidget* widget, GtkDialog* dialog) {
  if (GTK_IS_BUTTON(widget) &&
      gtk_dialog_get_response_for_widget(dialog, widget) >= 0)
    return gtk_widget_get_parent(widget);
  for (auto* child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child))
    if (auto* area = ResponseArea(child, dialog)) return area;
  return nullptr;
}

inline bool BoundResponses(GtkWidget* dialog, const GdkRectangle& bounds) {
  auto* area = ResponseArea(dialog, GTK_DIALOG(dialog));
  if (!GTK_IS_BOX(area)) return false;
  int minimum, natural;
  gtk_widget_measure(area, GTK_ORIENTATION_HORIZONTAL, -1, &minimum,
                     &natural, nullptr, nullptr);
  if (std::max(minimum, natural) <= bounds.width * 3 / 4) return false;
  auto* box = gtk_widget_get_parent(area);
  if (!GTK_IS_BOX(box)) return false;
  auto* previous = gtk_widget_get_prev_sibling(area);
  g_object_ref(area);
  gtk_box_remove(GTK_BOX(box), area);
  gtk_orientable_set_orientation(GTK_ORIENTABLE(area), GTK_ORIENTATION_VERTICAL);
  gtk_box_set_homogeneous(GTK_BOX(area), FALSE);
  auto* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
                                 GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll),
                                             std::max(1, bounds.height / 2));
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), area);
  g_object_unref(area);
  gtk_box_insert_child_after(GTK_BOX(box), scroll, previous);
  PrepareBoundedLabels(area, std::max(1, bounds.width / 2));
  // A focused response must fit its viewport. Measure the real native button
  // height at the row's natural width before choosing a wider wrapping budget.
  // This uses GTK's actual font, padding and height-for-width measurement.
  gtk_widget_measure(area, GTK_ORIENTATION_HORIZONTAL, -1, &minimum,
                     &natural, nullptr, nullptr);
  for (auto* button = gtk_widget_get_first_child(area); button;
       button = gtk_widget_get_next_sibling(button)) {
    int minimum_height, natural_height;
    gtk_widget_measure(button, GTK_ORIENTATION_VERTICAL, natural,
                       &minimum_height, &natural_height, nullptr, nullptr);
    if (std::max(minimum_height, natural_height) > bounds.height / 2) {
      PrepareBoundedLabels(area, std::max(1, bounds.width * 3 / 4));
      break;
    }
  }
  return true;
}

inline void BoundInitialContent(GtkWidget* dialog) {
  auto* display = gtk_widget_get_display(dialog);
  auto* parent = gtk_window_get_transient_for(GTK_WINDOW(dialog));
  GdkMonitor* monitor = nullptr;
  if (parent) {
    if (auto* surface = gtk_native_get_surface(GTK_NATIVE(parent)))
      monitor = gdk_display_get_monitor_at_surface(display, surface);
  }
  if (monitor) g_object_ref(monitor);
  else monitor = GDK_MONITOR(g_list_model_get_item(
      gdk_display_get_monitors(display), 0));
  if (!monitor) return;
  GdkRectangle bounds;
  gdk_monitor_get_geometry(monitor, &bounds);
  g_object_unref(monitor);
  const bool bounded_responses = BoundResponses(dialog, bounds);
  int minimum_width, natural_width, minimum_height, natural_height;
  gtk_widget_measure(dialog, GTK_ORIENTATION_HORIZONTAL, -1, &minimum_width,
                     &natural_width, nullptr, nullptr);
  if (!bounded_responses &&
      std::max(minimum_width, natural_width) <= bounds.width * 3 / 4) {
    gtk_widget_measure(dialog, GTK_ORIENTATION_VERTICAL,
                       std::max(1, bounds.width * 3 / 4), &minimum_height,
                       &natural_height, nullptr, nullptr);
    if (std::max(minimum_height, natural_height) <= bounds.height * 3 / 4)
      return;
  }
  auto* area = gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog));
  auto* box = gtk_widget_get_parent(area);
  if (!GTK_IS_BOX(box)) return;
  auto* previous = gtk_widget_get_prev_sibling(area);
  g_object_ref(area);
  gtk_box_remove(GTK_BOX(box), area);
  if (auto* titlebar = gtk_window_get_titlebar(GTK_WINDOW(dialog))) {
    // Preserve the native title font/style and full accessible text. A custom
    // empty titlebar leaves the window title property intact for the compositor.
    g_object_ref(titlebar);
    gtk_window_set_titlebar(GTK_WINDOW(dialog),
                            gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
    // The original CSD titlebar may paint its border outside its allocation.
    // Give it the message area's native spacing inside the clipped viewport.
    const int spacing = gtk_box_get_spacing(GTK_BOX(area));
    gtk_widget_set_margin_start(titlebar, spacing);
    gtk_widget_set_margin_end(titlebar, spacing);
    gtk_box_prepend(GTK_BOX(area), titlebar);
    g_object_unref(titlebar);
  }
  auto* scroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
                                 GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll),
                                                  TRUE);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll),
                                                   TRUE);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll),
                                             std::max(1, bounds.height / (bounded_responses ? 4 : 2)));
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), area);
  g_object_unref(area);
  gtk_box_insert_child_after(GTK_BOX(box), scroll, previous);
  // Resolve metrics after reparenting under this dialog's CSS root, retaining
  // the actual native title/body fonts rather than the detached default style.
  PrepareBoundedLabels(area, std::max(1, bounds.width / 2));
}

inline void Initialize(GtkWidget* dialog, State* state) {
  if (state->initialized || !gtk_widget_get_mapped(dialog) ||
      gtk_widget_get_width(dialog) <= 0)
    return;
  // Mapping already has the first native allocation. Capture its font/width
  // together before a queued settings notification can resize the dialog and
  // before the first frame callback, which is allowed to run later.
  Collect(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(dialog)), state);
  if (auto* titlebar = gtk_window_get_titlebar(GTK_WINDOW(dialog)))
    Collect(titlebar, state, gtk_window_get_title(GTK_WINDOW(dialog)));
  if (auto* responses = ResponseArea(dialog, GTK_DIALOG(dialog)))
    Collect(responses, state);
  state->initialized = true;
}

inline gboolean Frame(GtkWidget* dialog, GdkFrameClock*, gpointer) {
  auto* state = static_cast<State*>(g_object_get_data(G_OBJECT(dialog), kState));
  Initialize(dialog, state);
  if (!state->initialized) return G_SOURCE_CONTINUE;
  for (const auto& budget : state->labels) {
    const double width = CharWidth(budget.label);
    int chars = budget.original_max_chars;
    if (width > 0 && width > budget.original_char_width + 0.01)
      chars = std::max(1, static_cast<int>(std::floor(budget.width / width)));
    // max-width-chars changes the native label's natural size, allowing actual
    // larger glyphs to wrap. Returning to the original font restores its hint.
    gtk_label_set_max_width_chars(budget.label, chars);
  }
  state->tick = 0;
  return G_SOURCE_REMOVE;
}

inline void Schedule(GtkWidget* dialog) {
  auto* state = static_cast<State*>(g_object_get_data(G_OBJECT(dialog), kState));
  Initialize(dialog, state);
  if (!state->tick && gtk_widget_get_mapped(dialog))
    state->tick = gtk_widget_add_tick_callback(dialog, Frame, nullptr, nullptr);
}
}  // namespace gtk_message_dialog_layout

inline void ConstrainGtkMessageDialogFontGrowth(GtkWidget* dialog) {
  using namespace gtk_message_dialog_layout;
  BoundInitialContent(dialog);
  g_object_set_data_full(G_OBJECT(dialog), kState, new State,
                        +[](gpointer data) { delete static_cast<State*>(data); });
  g_signal_connect(dialog, "map",
                   G_CALLBACK(+[](GtkWidget* widget, gpointer) {
                     Schedule(widget);
                   }), nullptr);
  // Connection is automatically removed with this dialog. No timeout, retained
  // dialog reference, window recreation, repositioning or keyboard interception.
  g_signal_connect_object(
      gtk_widget_get_settings(dialog), "notify",
      G_CALLBACK(+[](GtkSettings*, GParamSpec*, GtkWidget* widget) {
        Schedule(widget);
      }), dialog, GConnectFlags(0));
}
}  // namespace lynxtron
#endif  // SHELL_COMMON_GTK4_MESSAGE_DIALOG_LAYOUT_H_
