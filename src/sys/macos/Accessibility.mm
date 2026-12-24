// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/macos/MacOS.h"

#import <AppKit/NSAccessibility.h>
#import <AppKit/NSWorkspace.h>

bool Mac_ReduceMotion() { return NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion; }
