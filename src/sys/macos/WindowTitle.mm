// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/macos/MacOS.h"

#include <QColor>
#include <QGuiApplication>

#import <AppKit/AppKit.h>

namespace {
    // nil without a real window: with another platform plugin ("offscreen") the number is no NSView. Messages to nil do nothing.
    NSWindow *windowOf(quintptr view) {
        if (QGuiApplication::platformName() != QLatin1String("cocoa")) return nil;
        return [(__bridge NSView *) reinterpret_cast<void *>(view) window];
    }
}

void Mac_HideWindowTitle(quintptr view) { [windowOf(view) setTitleVisibility:NSWindowTitleHidden]; }

// The bar keeps its buttons and stays the place to drag the window by; it only takes the colour of the page below.
void Mac_SetTitleBarBackground(quintptr view, const QColor &background) {
    NSWindow *const window = windowOf(view);
    if (window == nil) return;
    NSColor *const colour = [NSColor colorWithSRGBRed:background.redF() green:background.greenF() blue:background.blueF() alpha:1];
    [window setTitlebarAppearsTransparent:YES];
    [window setBackgroundColor:colour];
    if (@available(macOS 11, *)) [window setTitlebarSeparatorStyle:NSTitlebarSeparatorStyleNone];
}
