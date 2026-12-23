// Draws the application icon. Usage: make_icon OUTPUT.iconset   SPDX-License-Identifier: MIT
import AppKit
let dir = CommandLine.arguments[1]
try! FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
for (pt, sc) in [(16, 1), (16, 2), (32, 1), (32, 2), (128, 1), (128, 2), (256, 1), (256, 2), (512, 1), (512, 2)] {
    let n = pt * sc, s = CGFloat(n)
    let r = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: n, pixelsHigh: n, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    NSGraphicsContext.saveGraphicsState(); NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: r)
    let box = NSBezierPath(roundedRect: NSRect(x: s * 0.09, y: s * 0.09, width: s * 0.82, height: s * 0.82), xRadius: s * 0.19, yRadius: s * 0.19)
    NSGradient(starting: NSColor(red: 0.12, green: 0.16, blue: 0.33, alpha: 1), ending: NSColor(red: 0.10, green: 0.45, blue: 0.55, alpha: 1))!.draw(in: box, angle: 60)
    let bars: [CGFloat] = [0.16, 0.34, 0.22, 0.46, 0.28, 0.4, 0.18]
    for (k, dy) in [CGFloat(0.13), -0.13].enumerated() {
        (k == 0 ? NSColor.white : NSColor(red: 0.45, green: 0.95, blue: 0.8, alpha: 1)).setFill()
        for (i, h) in bars.enumerated() { let H = h * s * 0.48; NSBezierPath(roundedRect: NSRect(x: s * (0.235 + 0.08 * CGFloat(i)), y: s * (0.5 + dy) - H / 2, width: s * 0.05, height: H), xRadius: s * 0.025, yRadius: s * 0.025).fill() }
    }
    NSGraphicsContext.restoreGraphicsState()
    try! r.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: "\(dir)/icon_\(pt)x\(pt)\(sc == 2 ? "@2x" : "").png"))
}
