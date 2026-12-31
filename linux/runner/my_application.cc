#include "my_application.h"
#include "osmium_plugin.h"

#include <flutter_linux/flutter_linux.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#include <gtk/gtkx.h>
#endif

#include "flutter/generated_plugin_registrant.h"

#ifdef HAVE_APPINDICATOR
#include <libayatana-appindicator/app-indicator.h>
#endif

#if defined(OSMIUM_LINUX_GAME)
static constexpr char kDisplayName[] = "Osmium Aleafy";
#else
static constexpr char kDisplayName[] = "Osmium";
#endif

struct _MyApplication {
  GtkApplication parent_instance;
  char** dart_entrypoint_arguments;
  GtkWindow* window;
  gboolean quitting;
#ifdef HAVE_APPINDICATOR
  AppIndicator* indicator;
#endif
};

G_DEFINE_TYPE(MyApplication, my_application, GTK_TYPE_APPLICATION)

// Called when first Flutter frame received.
static void first_frame_cb(MyApplication* self, FlView* view) {
  gtk_widget_show(gtk_widget_get_toplevel(GTK_WIDGET(view)));
}

#ifdef HAVE_APPINDICATOR
// Brings the main window back from the tray.
static void tray_show_window(GtkMenuItem* item, MyApplication* self) {
  (void)item;
  g_application_activate(G_APPLICATION(self));
}

// Explicit quit always exits, even with other windows open.
static void tray_quit(GtkMenuItem* item, MyApplication* self) {
  (void)item;
  self->quitting = TRUE;
  g_application_quit(G_APPLICATION(self));
}

static void my_application_setup_tray(MyApplication* self) {
  GtkWidget* menu = gtk_menu_new();
  GtkWidget* show_item = gtk_menu_item_new_with_label("显示主窗口");
  g_signal_connect(show_item, "activate", G_CALLBACK(tray_show_window), self);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), show_item);
  gtk_widget_show(show_item);

  GtkWidget* separator = gtk_separator_menu_item_new();
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), separator);
  gtk_widget_show(separator);

  g_autofree gchar* quit_label = g_strdup_printf("退出 %s", kDisplayName);
  GtkWidget* quit_item = gtk_menu_item_new_with_label(quit_label);
  g_signal_connect(quit_item, "activate", G_CALLBACK(tray_quit), self);
  gtk_menu_shell_append(GTK_MENU_SHELL(menu), quit_item);
  gtk_widget_show(quit_item);

  // app_indicator_new is marked deprecated in libayatana-appindicator but is
  // still the portable entry point; newer headers only add *_with_path.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
  AppIndicator* indicator = app_indicator_new(APPLICATION_ID,
                                              APPLICATION_ID,
                                              APP_INDICATOR_CATEGORY_APPLICATION_STATUS);
#pragma GCC diagnostic pop
  if (!indicator) return;
#ifdef APP_INDICATOR_SIGNAL_ACTIVATE_EVENT
  // Tray hosts can deliver a double-click as one or two activations.
  // Always present the existing window, never toggle its visibility.
  g_signal_connect_swapped(indicator, APP_INDICATOR_SIGNAL_ACTIVATE_EVENT,
                           G_CALLBACK(g_application_activate), self);
#endif
  app_indicator_set_status(indicator, APP_INDICATOR_STATUS_ACTIVE);
  app_indicator_set_title(indicator, kDisplayName);
  app_indicator_set_menu(indicator, GTK_MENU(menu));
  self->indicator = indicator;
}

static gboolean tray_available(MyApplication* self) {
  if (!self->indicator) return FALSE;
  gboolean connected = FALSE;
  g_object_get(self->indicator, "connected", &connected, nullptr);
  if (connected) return TRUE;
#ifdef GDK_WINDOWING_X11
  // AppIndicator's XEmbed fallback has no StatusNotifier watcher.
  g_autoptr(GList) windows = gtk_window_list_toplevels();
  for (GList* it = windows; it; it = it->next) {
    if (GTK_IS_PLUG(it->data) && gtk_plug_get_embedded(GTK_PLUG(it->data)))
      return TRUE;
  }
#endif
  return FALSE;
}
#endif

static gboolean my_application_close_request(GtkWidget* widget,
                                             GdkEvent* event,
                                             MyApplication* self) {
  (void)event;
  if (self->quitting) return FALSE;
#ifdef HAVE_APPINDICATOR
  if (tray_available(self)) {
    gtk_widget_hide(widget);
    return TRUE;
  }
#endif
  // File windows still depend on the main isolate for signaling.
  if (g_list_length(gtk_application_get_windows(GTK_APPLICATION(self))) > 1) {
    gtk_window_iconify(self->window);
    return TRUE;
  }
  return FALSE;
}

// Implements GApplication::activate.
static void my_application_activate(GApplication* application) {
  MyApplication* self = MY_APPLICATION(application);
  // Activating an app that already has a window (e.g. clicking the dock icon
  // while it sits in the tray) must bring that window back, not open a second
  // one.
  if (self->window) {
    gtk_widget_show(GTK_WIDGET(self->window));
    gtk_window_deiconify(self->window);
    gtk_window_present(self->window);
    return;
  }
  GtkWindow* window =
      GTK_WINDOW(gtk_application_window_new(GTK_APPLICATION(application)));
  gboolean wayland = FALSE;
#ifdef GDK_WINDOWING_WAYLAND
  wayland = GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(GTK_WIDGET(window)));
#endif

#ifdef OSMIUM_LINUX_GAME
  // An invisible custom titlebar keeps GTK's native edge resize handles.
  gtk_window_set_title(window, kDisplayName);
  if (g_strcmp0(self->dart_entrypoint_arguments[0], "--osmium-file-window") != 0) {
    GtkWidget* titlebar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_no_show_all(titlebar, TRUE);
    gtk_window_set_titlebar(window, titlebar);
    gtk_widget_hide(titlebar);
    gtk_style_context_add_class(gtk_widget_get_style_context(GTK_WIDGET(window)),
                                "osmium-main");
    g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "window.osmium-main, window.osmium-main decoration {"
        " border: none; border-radius: 0; box-shadow: none; }"
        "window.osmium-main decoration { margin: 6px; }", -1, nullptr);
    gtk_style_context_add_provider_for_screen(gtk_window_get_screen(window),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  }
#else
  // Use a header bar when running in GNOME as this is the common style used
  // by applications and is the setup most users will be using (e.g. Ubuntu
  // desktop).
  // If running on X and not using GNOME then just use a traditional title bar
  // in case the window manager does more exotic layout, e.g. tiling.
  // If running on Wayland assume the header bar will work (may need changing
  // if future cases occur).
  gboolean use_header_bar = TRUE;
#ifdef GDK_WINDOWING_X11
  GdkScreen* screen = gtk_window_get_screen(window);
  if (GDK_IS_X11_SCREEN(screen)) {
    const gchar* wm_name = gdk_x11_screen_get_window_manager_name(screen);
    if (g_strcmp0(wm_name, "GNOME Shell") != 0) {
      use_header_bar = FALSE;
    }
  }
#endif
  if (use_header_bar) {
    GtkHeaderBar* header_bar = GTK_HEADER_BAR(gtk_header_bar_new());
    gtk_widget_show(GTK_WIDGET(header_bar));
    gtk_header_bar_set_title(header_bar, kDisplayName);
    gtk_header_bar_set_show_close_button(header_bar, TRUE);
    gtk_window_set_titlebar(window, GTK_WIDGET(header_bar));
  } else {
    gtk_window_set_title(window, kDisplayName);
  }

#endif

#if defined(OSMIUM_LINUX_GAME)
  gtk_window_set_default_size(window, 1120, 760);
  gtk_widget_set_size_request(GTK_WIDGET(window), 860, 600);
#else
  gtk_window_set_default_size(window, 1280, 720);
#endif

  g_autoptr(FlDartProject) project = fl_dart_project_new();
#if defined(__aarch64__)
  // Use Skia for compatibility with software OpenGL on ARM64.
  fl_dart_project_set_enable_impeller(project, FALSE);
#else
  // Wayland also needs to run in sessions that provide software EGL.
  if (wayland) fl_dart_project_set_enable_impeller(project, FALSE);
#endif
  fl_dart_project_set_dart_entrypoint_arguments(
      project, self->dart_entrypoint_arguments);

  // Flutter consumes delete-event when its view is realized. Register first
  // so closing the main window can hide it without shutting down the engine.
  self->window = window;
  self->quitting = FALSE;
  g_signal_connect(window, "delete-event",
                   G_CALLBACK(my_application_close_request), self);

  FlView* view = fl_view_new(project);
  GdkRGBA background_color;
  // Background defaults to black, override it here if necessary, e.g. #00000000
  // for transparent.
  gdk_rgba_parse(&background_color, "#000000");
  fl_view_set_background_color(view, &background_color);
  gtk_widget_show(GTK_WIDGET(view));
  gtk_container_add(GTK_CONTAINER(window), GTK_WIDGET(view));

  // On Wayland the compositor configures the surface after the window maps.
  if (!wayland)
    g_signal_connect_swapped(view, "first-frame", G_CALLBACK(first_frame_cb),
                             self);
  gtk_widget_realize(GTK_WIDGET(view));

  fl_register_plugins(FL_PLUGIN_REGISTRY(view));
  RegisterOsmiumPlugin(view, window);

  if (wayland) gtk_widget_show(GTK_WIDGET(window));
  gtk_widget_grab_focus(GTK_WIDGET(view));

#ifdef HAVE_APPINDICATOR
  my_application_setup_tray(self);
#endif
}

// Implements GApplication::local_command_line.
static gboolean my_application_local_command_line(GApplication* application,
                                                  gchar*** arguments,
                                                  int* exit_status) {
  MyApplication* self = MY_APPLICATION(application);
  // Strip out the first argument as it is the binary name.
  self->dart_entrypoint_arguments = g_strdupv(*arguments + 1);
  // Only the file window entrypoint starts a separate Flutter engine.
  if (g_strv_length(self->dart_entrypoint_arguments) == 2 &&
      g_str_equal(self->dart_entrypoint_arguments[0], "--osmium-file-window"))
    g_application_set_flags(application, G_APPLICATION_NON_UNIQUE);

  g_autoptr(GError) error = nullptr;
  if (!g_application_register(application, nullptr, &error)) {
    g_warning("Failed to register: %s", error->message);
    *exit_status = 1;
    return TRUE;
  }

  g_application_activate(application);
  *exit_status = 0;

  return TRUE;
}

// Implements GApplication::startup.
static void my_application_startup(GApplication* application) {
  // MyApplication* self = MY_APPLICATION(object);

  // Perform any actions required at application startup.

  G_APPLICATION_CLASS(my_application_parent_class)->startup(application);
}

// Implements GApplication::shutdown.
static void my_application_shutdown(GApplication* application) {
  // MyApplication* self = MY_APPLICATION(object);

  // Perform any actions required at application shutdown.

  G_APPLICATION_CLASS(my_application_parent_class)->shutdown(application);
}

// Implements GObject::dispose.
static void my_application_dispose(GObject* object) {
  MyApplication* self = MY_APPLICATION(object);
  g_clear_pointer(&self->dart_entrypoint_arguments, g_strfreev);
  G_OBJECT_CLASS(my_application_parent_class)->dispose(object);
}

static void my_application_class_init(MyApplicationClass* klass) {
  G_APPLICATION_CLASS(klass)->activate = my_application_activate;
  G_APPLICATION_CLASS(klass)->local_command_line =
      my_application_local_command_line;
  G_APPLICATION_CLASS(klass)->startup = my_application_startup;
  G_APPLICATION_CLASS(klass)->shutdown = my_application_shutdown;
  G_OBJECT_CLASS(klass)->dispose = my_application_dispose;
}

static void my_application_init(MyApplication* self) {}

MyApplication* my_application_new() {
  // Set the program name to the application ID, which helps various systems
  // like GTK and desktop environments map this running application to its
  // corresponding .desktop file. This ensures better integration by allowing
  // the application to be recognized beyond its binary name.
  g_set_prgname(APPLICATION_ID);

  return MY_APPLICATION(g_object_new(my_application_get_type(),
                                     "application-id", APPLICATION_ID, nullptr));
}
