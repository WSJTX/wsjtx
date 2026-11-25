#include "NativeAppearance.hpp"

#import <AppKit/AppKit.h>

void setMacApplicationAppearance (std::optional<bool> dark)
{
  if (@available(macOS 10.14, *))
    {
      NSAppearanceName name = nil;
      if (dark) name = *dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua;
      auto * current = NSApp.appearance;
      if (name ? ![current.name isEqualToString:name] : current != nil)
        NSApp.appearance = name ? [NSAppearance appearanceNamed:name] : nil;
    }
}
