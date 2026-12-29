#include "my_application.h"
#include <X11/Xlib.h>

#if defined(OSMIUM_LINUX_GAME)
namespace {
void UseGameDirectory(const char* key, const char* defaultPath) {
  const char* value = g_getenv(key);
  g_autofree gchar* fallback = nullptr;
  if (!value || !g_path_is_absolute(value)) {
    fallback = g_build_filename(g_get_home_dir(), defaultPath, nullptr);
    value = fallback;
  }
  g_autofree gchar* directory = g_build_filename(value, "osmium-game", nullptr);
  g_setenv(key, directory, TRUE);
}
}  // namespace
#endif

int main(int argc, char** argv) {
#if defined(OSMIUM_LINUX_GAME)
  UseGameDirectory("XDG_CONFIG_HOME", ".config");
  UseGameDirectory("XDG_DATA_HOME", ".local/share");
  UseGameDirectory("XDG_CACHE_HOME", ".cache");
  UseGameDirectory("XDG_STATE_HOME", ".local/state");
#endif
  XInitThreads();
  g_autoptr(MyApplication) app = my_application_new();
  return g_application_run(G_APPLICATION(app), argc, argv);
}
