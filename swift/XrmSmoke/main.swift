import Foundation
import CXrmCore
import XrmKit

let screen = XrmEngine.screenFromTwoCorners(
    topLeft: xrm_vec3_t(x: -0.8, y: 1.75, z: -2.5),
    bottomRight: xrm_vec3_t(x: 0.8, y: 0.85, z: -2.5),
    viewerPos: xrm_vec3_t(x: 0.0, y: 1.25, z: 0.0)
)
precondition(abs(screen.width_m - 1.6) < 0.001, "Expected 1.6m screen width")
precondition(abs(screen.height_m - 0.9) < 0.001, "Expected 0.9m screen height")
precondition(screen.normal.z > 0.99, "Expected screen normal facing viewer (+Z)")

let demoPath = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "demo_out/demo.xrm"
if FileManager.default.fileExists(atPath: demoPath) {
    let rawBytes = try Data(contentsOf: URL(fileURLWithPath: demoPath))
    let streamPack = try XrmPack(streamSize: UInt64(rawBytes.count)) { offset, length in
        let start = Int(offset)
        guard start + length <= rawBytes.count else { return nil }
        return rawBytes.subdata(in: start..<(start + length))
    }
    let eng = XrmEngine(pack: streamPack)
    eng.setDirectPTS(2500.0, deviceTimeMs: 1000.0, isPlaying: true)
    let frame = eng.tickFrame(deviceTimeMs: 1000.0)
    precondition(frame.hasLighting, "Expected lighting sample in streamed pack")
    precondition(!frame.activeEvents.isEmpty, "Expected active v1.1 events at t=2.5s")
    let range = try streamPack.entryRange(named: "manifest.json")
    precondition(range.size > 20, "Expected valid manifest byte range")
    print("[XrmKit Swift 6] Streamed pack verified: events=\(frame.activeEvents.count), zones=\(frame.lighting?.zones.count ?? 0), manifestSize=\(range.size)")
}

print("[XrmKit Swift 6] 2-corner TV calibration verified: \(screen.width_m)m x \(screen.height_m)m")
