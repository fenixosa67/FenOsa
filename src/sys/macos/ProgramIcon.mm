#include "include/sys/macos/MacOS.h"
#include <QIcon>
#include <QPixmap>
#import <AppKit/AppKit.h>

// Ask Launch Services for the bundle icon even if it is stored in Assets.car.
QIcon Mac_ProgramIcon(const QString &path) {
    @autoreleasepool {
        NSImage *icon = [NSWorkspace.sharedWorkspace iconForFile:path.toNSString()];
        if (!icon) return {};
        NSRect rect = NSMakeRect(0, 0, 64, 64);
        CGImageRef image = [icon CGImageForProposedRect:&rect context:nil hints:nil];
        if (!image) return {};
        QImage pixels(64, 64, QImage::Format_ARGB32_Premultiplied);
        pixels.fill(Qt::transparent);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef context = CGBitmapContextCreate(pixels.bits(), 64, 64, 8, pixels.bytesPerLine(),
            space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
        CGColorSpaceRelease(space);
        if (!context) return {};
        CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
        CGContextDrawImage(context, CGRectMake(0, 0, 64, 64), image);
        CGContextRelease(context);
        return QIcon(QPixmap::fromImage(pixels));
    }
}
