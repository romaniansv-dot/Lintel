#!/usr/bin/env python3
from pathlib import Path
import json,subprocess
root=Path(__file__).resolve().parents[1]
assets=root/'Assets.xcassets';icon=assets/'AppIcon.appiconset'
icon.mkdir(parents=True,exist_ok=True)
(assets/'Contents.json').write_text(json.dumps({'info':{'author':'xcode','version':1}}))
(icon/'Contents.json').write_text(json.dumps({'images':[{'filename':'AppIcon.png','idiom':'universal','platform':'ios','size':'1024x1024'}],'info':{'author':'xcode','version':1}}))
script=root/'build-icon.swift'
script.write_text('''import AppKit
let image = NSImage(size: NSSize(width: 1024, height: 1024))
image.lockFocus()
NSColor(calibratedRed: 0.96, green: 0.97, blue: 0.99, alpha: 1).setFill()
NSRect(x: 0, y: 0, width: 1024, height: 1024).fill()
NSColor(calibratedRed: 0.15, green: 0.42, blue: 0.83, alpha: 1).setFill()
NSBezierPath(roundedRect: NSRect(x: 150,y: 270,width: 724,height: 360),xRadius: 76,yRadius: 76).fill()
NSColor.white.setFill()
NSBezierPath(roundedRect: NSRect(x: 220,y: 345,width: 584,height: 40),xRadius: 20,yRadius: 20).fill()
NSBezierPath(roundedRect: NSRect(x: 472,y: 500,width: 80,height: 300),xRadius: 24,yRadius: 24).fill()
let arrow=NSBezierPath();arrow.move(to:NSPoint(x:360,y:570));arrow.line(to:NSPoint(x:512,y:415));arrow.line(to:NSPoint(x:664,y:570));arrow.close();arrow.fill()
image.unlockFocus()
let rep=NSBitmapImageRep(data:image.tiffRepresentation!)!
try rep.representation(using:.png,properties:[:])!.write(to:URL(fileURLWithPath:CommandLine.arguments[1]))
''')
subprocess.run(['swift',str(script),str(icon/'AppIcon.png')],check=True)
script.unlink()
