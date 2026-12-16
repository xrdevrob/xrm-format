import Foundation
import CXrmCore

public enum XrmKitError: Error, Equatable {
    case openFailed(Int32)
    case entryNotFound(String)
}

/// Safe Swift 6 RAII wrapper around an uncompressed `.xrm` spatial cinema pack.
public final class XrmPack: @unchecked Sendable {
    internal let raw: OpaquePointer

    public init(filePath: String) throws {
        var err = XRM_OK
        guard let ptr = xrm_pack_open_file(filePath, &err), err == XRM_OK else {
            throw XrmKitError.openFailed(err.rawValue)
        }
        self.raw = ptr
    }

    deinit {
        xrm_pack_close(raw)
    }

    public var info: xrm_pack_info_t {
        var out = xrm_pack_info_t()
        _ = xrm_pack_get_info(raw, &out)
        return out
    }

    /// Zero-copy read of an embedded asset inside the `.xrm` archive (e.g., `assets/visionos/hero.usdz`).
    public func entryData(named path: String) throws -> Data {
        var ptr: UnsafePointer<UInt8>?
        var size: Int = 0
        let err = xrm_pack_get_entry(raw, path, &ptr, &size)
        guard err == XRM_OK, let validPtr = ptr else {
            throw XrmKitError.entryNotFound(path)
        }
        return Data(bytesNoCopy: UnsafeMutableRawPointer(mutating: validPtr),
                    count: size,
                    deallocator: .none)
    }
}

/// Safe Swift 6 RAII wrapper around `xrm_engine_t` for Apple Vision Pro (RealityKit) & macOS.
public final class XrmEngine: @unchecked Sendable {
    private let pack: XrmPack
    private let raw: OpaquePointer

    public init(pack: XrmPack) {
        self.pack = pack
        self.raw = xrm_engine_create(pack.raw)
    }

    deinit {
        xrm_engine_destroy(raw)
    }

    public func setRoom(_ room: xrm_room_state_t) {
        var copy = room
        xrm_engine_set_room(raw, &copy)
    }

    public static func screenFromTwoCorners(
        topLeft: xrm_vec3_t,
        bottomRight: xrm_vec3_t,
        viewerPos: xrm_vec3_t
    ) -> xrm_screen_frame_t {
        var out = xrm_screen_frame_t()
        xrm_screen_from_two_corners(topLeft, bottomRight, viewerPos, &out)
        return out
    }

    public func setDirectPTS(_ ptsMs: Double, deviceTimeMs: Double, isPlaying: Bool) {
        xrm_engine_set_direct_pts(raw, ptsMs, deviceTimeMs, isPlaying)
    }

    @discardableResult
    public func pushMicPCM(_ samples16kHz: [Float], deviceTimeMs: Double) -> xrm_sync_status_t {
        var status = xrm_sync_status_t()
        samples16kHz.withUnsafeBufferPointer { buf in
            if let base = buf.baseAddress {
                _ = xrm_engine_push_mic_pcm(raw, base, buf.count, deviceTimeMs, &status)
            }
        }
        return status
    }

    public func tick(deviceTimeMs: Double) -> xrm_frame_output_t {
        var frame = xrm_frame_output_t()
        xrm_engine_tick(raw, deviceTimeMs, &frame)
        return frame
    }
}
