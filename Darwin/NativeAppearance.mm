#include "NativeAppearance.hpp"

#import <AppKit/AppKit.h>

#include <utility>

namespace
{
  int effective_appearance_context;
}

@interface WSJTXAppearanceObserver : NSObject
{
@public
  std::function<void()> changed;
}
@end

@implementation WSJTXAppearanceObserver
- (void)observeValueForKeyPath:(NSString *)keyPath ofObject:(id)object
                       change:(NSDictionary *)change context:(void *)context
{
  if (context == &effective_appearance_context)
    {
      if (changed) changed ();
    }
  else
    [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
}
@end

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

std::optional<bool> macApplicationDarkAppearance ()
{
  if (@available(macOS 10.14, *))
    {
      auto * match = [NSApp.effectiveAppearance
        bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
      if (match) return [match isEqualToString:NSAppearanceNameDarkAqua];
    }
  return std::nullopt;
}

bool macApplicationIncreasedContrast ()
{
  return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldIncreaseContrast;
}

struct MacAppearanceObserver::Impl
{
  explicit Impl (std::function<void()> changed)
    : observer_ {[[WSJTXAppearanceObserver alloc] init]}
  {
    observer_->changed = std::move (changed);
    if (@available(macOS 10.14, *))
      {
        app_ = NSApp;
        [app_ addObserver:observer_ forKeyPath:@"effectiveAppearance"
                 options:0 context:&effective_appearance_context];
      }
    auto * observer = observer_;
    contrast_observer_ = [NSWorkspace.sharedWorkspace.notificationCenter
      addObserverForName:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
                  object:nil queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification *) {
                if (observer->changed) observer->changed ();
              }];
  }

  ~Impl ()
  {
    observer_->changed = {};
    [app_ removeObserver:observer_ forKeyPath:@"effectiveAppearance" context:&effective_appearance_context];
    [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:contrast_observer_];
    [observer_ release];
  }

  NSApplication * app_ {};
  WSJTXAppearanceObserver * observer_;
  id contrast_observer_ {};
};

MacAppearanceObserver::MacAppearanceObserver (std::function<void()> changed)
  : impl_ {std::make_unique<Impl> (std::move (changed))}
{
}

MacAppearanceObserver::~MacAppearanceObserver () = default;
