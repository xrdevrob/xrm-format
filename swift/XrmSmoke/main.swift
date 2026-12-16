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
print("[XrmKit Swift 6] 2-corner TV calibration verified: \(screen.width_m)m x \(screen.height_m)m")
