// Draws the background of the disk image window: an arrow from the app to the Applications folder.
// Usage: dmg_background OUTPUT.tiff   SPDX-License-Identifier: MIT
import AppKit
let size = NSSize(width: 560, height: 430)
func draw(_ scale: CGFloat) -> NSBitmapImageRep {
    let r = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(size.width * scale), pixelsHigh: Int(size.height * scale), bitsPerSample: 8,
                             samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    r.size = size
    NSGraphicsContext.saveGraphicsState(); defer { NSGraphicsContext.restoreGraphicsState() }
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: r)
    NSGradient(starting: NSColor(white: 0.98, alpha: 1), ending: NSColor(white: 0.90, alpha: 1))!.draw(in: NSRect(origin: .zero, size: size), angle: -90)
    let p = NSBezierPath(); p.lineWidth = 5; p.lineCapStyle = .round; p.lineJoinStyle = .round
    let y = size.height - 165
    p.move(to: NSPoint(x: 254, y: y)); p.line(to: NSPoint(x: 306, y: y))
    p.move(to: NSPoint(x: 289, y: y + 17)); p.line(to: NSPoint(x: 306, y: y)); p.line(to: NSPoint(x: 289, y: y - 17))
    NSColor(white: 0.62, alpha: 1).setStroke(); p.stroke()
    return r
}
try! NSBitmapImageRep.representationOfImageReps(in: [draw(1), draw(2)], using: .tiff, properties: [:])!.write(to: URL(fileURLWithPath: CommandLine.arguments[1]))
