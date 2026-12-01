#ifndef WSJTX_NATIVE_APPEARANCE_HPP
#define WSJTX_NATIVE_APPEARANCE_HPP

#include <functional>
#include <memory>
#include <optional>

void setMacApplicationAppearance (std::optional<bool> dark);
std::optional<bool> macApplicationDarkAppearance ();
bool macApplicationIncreasedContrast ();

class MacAppearanceObserver
{
public:
  explicit MacAppearanceObserver (std::function<void()> changed);
  ~MacAppearanceObserver ();

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

#endif
