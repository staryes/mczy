// No-op shim for fcitx's logging. Upstream Log.h includes this and declares a
// log category; mczy-engine has no fcitx log sink, so the macros swallow output.
// Only needs to *compile* -- the stream expression is discarded at runtime.
#ifndef MCZY_SHIM_FCITX_UTILS_LOG_H_
#define MCZY_SHIM_FCITX_UTILS_LOG_H_

#include <ostream>

namespace mczy_shim {
struct NullStream {
  template <typename T>
  NullStream& operator<<(const T&) { return *this; }
  NullStream& operator<<(std::ostream& (*)(std::ostream&)) { return *this; }
};
}  // namespace mczy_shim

#define FCITX_DECLARE_LOG_CATEGORY(name) \
  inline constexpr int name##_mczy_shim_unused = 0
#define FCITX_LOGC(category, level) ::mczy_shim::NullStream()

#endif  // MCZY_SHIM_FCITX_UTILS_LOG_H_
