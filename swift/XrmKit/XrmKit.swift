import Foundation
import CXrmCore

public enum XrmKitError: Error, Equatable, Sendable {
    case openFailed(Int32)
    case entryNotFound(String)
    case remoteHeaderFailed(String)
}

public enum XrmEventType: UInt32, Sendable {
    case unknown               = 0
    case roomShader            = 1
    case entitySpawn           = 2
    case environmentTransition = 3
    case haptic                = 4
    case atmosphericField      = 5
    case surfaceProjection     = 6
    case portalWorld           = 7

    public init(cType: xrm_event_type_t) {
        self = XrmEventType(rawValue: cType.rawValue) ?? .unknown
    }
}

public enum XrmAnchor: UInt32, Sendable {
    case screenFrame = 0
    case screenWall  = 1
    case floor       = 2
    case ceiling     = 3
    case roomBounds  = 4
    case viewerHead  = 5
    case viewerPalm  = 6

    public init(cAnchor: xrm_anchor_t) {
        self = XrmAnchor(rawValue: cAnchor.rawValue) ?? .screenFrame
    }
}

public enum XrmSyncState: UInt32, Sendable {
    case unlocked = 0
    case locking  = 1
    case locked   = 2
    case paused   = 3

    public init(cState: xrm_sync_state_t) {
        self = XrmSyncState(rawValue: cState.rawValue) ?? .unlocked
    }
}

public struct XrmColor: Equatable, Sendable {
    public let r: Float
    public let g: Float
    public let b: Float

    public init(r: Float, g: Float, b: Float) {
        self.r = r
        self.g = g
        self.b = b
    }

    public init(cRgb: xrm_rgb_t) {
        self.r = Float(cRgb.r) / 255.0
        self.g = Float(cRgb.g) / 255.0
        self.b = Float(cRgb.b) / 255.0
    }
}

public struct XrmLightingSample: Equatable, Sendable {
    public let zonesTop: Int
    public let zonesBottom: Int
    public let zonesLeft: Int
    public let zonesRight: Int
    public let zones: [XrmColor]
    public let avgLuma: Float
    public let bassEnergy: Float

    public init(cSample: xrm_lighting_sample_t) {
        self.zonesTop = Int(cSample.zones_top)
        self.zonesBottom = Int(cSample.zones_bottom)
        self.zonesLeft = Int(cSample.zones_left)
        self.zonesRight = Int(cSample.zones_right)
        self.avgLuma = Float(cSample.avg_luma) / 255.0
        self.bassEnergy = Float(cSample.bass_energy) / 255.0

        let count = min(Int(cSample.total_zones), Int(XRM_MAX_LIGHTING_ZONES))
        var out: [XrmColor] = []
        out.reserveCapacity(count)
        withUnsafeBytes(of: cSample.zones) { rawBuf in
            let typed = rawBuf.bindMemory(to: xrm_rgb_t.self)
            for i in 0..<count {
                out.append(XrmColor(cRgb: typed[i]))
            }
        }
        self.zones = out
    }

    private func averageRange(_ start: Int, _ count: Int) -> XrmColor {
        guard count > 0, start < zones.count else { return XrmColor(r: 0.08, g: 0.11, b: 0.18) }
        let end = min(start + count, zones.count)
        let n = Float(max(1, end - start))
        var sr: Float = 0, sg: Float = 0, sb: Float = 0
        for i in start..<end {
            sr += zones[i].r; sg += zones[i].g; sb += zones[i].b
        }
        return XrmColor(r: sr / n, g: sg / n, b: sb / n)
    }

    public var topColor: XrmColor { averageRange(0, zonesTop) }
    public var rightColor: XrmColor { averageRange(zonesTop, zonesRight) }
    public var bottomColor: XrmColor { averageRange(zonesTop + zonesRight, zonesBottom) }
    public var leftColor: XrmColor { averageRange(zonesTop + zonesRight + zonesBottom, zonesLeft) }
    public var centerColor: XrmColor { averageRange(0, zones.count) }
}

public struct XrmActiveEvent: Identifiable, Equatable, Sendable {
    public let id: String
    public let assetId: String
    public let effectName: String
    public let spzUri: String
    public let type: XrmEventType
    public let anchor: XrmAnchor
    public let startMs: UInt32
    public let endMs: UInt32
    public let progress: Float
    public let worldPos: SIMD3<Float>
    public let velocity: SIMD3<Float>
    public let color: XrmColor
    public let density: Float
    public let turbulence: Float
    public let stepInsideScale: Float
    public let scale: Float
    public let intensity: Float
    public let passthroughOpacity: Float
    public let interactionActive: Bool

    public init(cEvent: xrm_active_event_t) {
        func cString<T>(_ tuple: T) -> String {
            withUnsafeBytes(of: tuple) { raw in
                let ptr = raw.bindMemory(to: CChar.self)
                if let nul = ptr.firstIndex(of: 0) {
                    return String(decoding: raw[..<nul], as: UTF8.self)
                }
                return String(decoding: raw, as: UTF8.self)
            }
        }
        self.id = cString(cEvent.id)
        self.assetId = cString(cEvent.asset_id)
        self.effectName = cString(cEvent.effect_name)
        self.spzUri = cString(cEvent.spz_uri)
        self.type = XrmEventType(cType: cEvent.type)
        self.anchor = XrmAnchor(cAnchor: cEvent.anchor)
        self.startMs = cEvent.start_ms
        self.endMs = cEvent.end_ms
        self.progress = cEvent.progress
        self.worldPos = SIMD3<Float>(cEvent.world_pos.x, cEvent.world_pos.y, cEvent.world_pos.z)
        self.velocity = SIMD3<Float>(cEvent.velocity.x, cEvent.velocity.y, cEvent.velocity.z)
        self.color = XrmColor(cRgb: cEvent.color)
        self.density = cEvent.density
        self.turbulence = cEvent.turbulence
        self.stepInsideScale = cEvent.step_inside_scale
        self.scale = cEvent.scale
        self.intensity = cEvent.intensity
        self.passthroughOpacity = cEvent.passthrough_opacity
        self.interactionActive = cEvent.interaction_active
    }
}

public struct XrmSyncStatus: Equatable, Sendable {
    public let state: XrmSyncState
    public let estimatedPtsMs: Double
    public let confidence: Float
    public let matchedVotes: UInt32

    public init(cStatus: xrm_sync_status_t) {
        self.state = XrmSyncState(cState: cStatus.state)
        self.estimatedPtsMs = cStatus.estimated_pts_ms
        self.confidence = cStatus.confidence
        self.matchedVotes = cStatus.matched_votes
    }
}

public struct XrmFrameOutput: Equatable, Sendable {
    public let ptsMs: Double
    public let syncState: XrmSyncState
    public let lighting: XrmLightingSample?
    public let activeEvents: [XrmActiveEvent]

    public var hasLighting: Bool { lighting != nil }

    public init(cFrame: xrm_frame_output_t) {
        self.ptsMs = cFrame.pts_ms
        self.syncState = XrmSyncState(cState: cFrame.sync_state)
        self.lighting = cFrame.has_lighting ? XrmLightingSample(cSample: cFrame.lighting) : nil

        let count = min(Int(cFrame.active_event_count), Int(XRM_MAX_ACTIVE_EVENTS))
        var events: [XrmActiveEvent] = []
        events.reserveCapacity(count)
        withUnsafeBytes(of: cFrame.active_events) { rawBuf in
            let typed = rawBuf.bindMemory(to: xrm_active_event_t.self)
            for i in 0..<count {
                events.append(XrmActiveEvent(cEvent: typed[i]))
            }
        }
        self.activeEvents = events
    }
}

private final class XrmStreamContext: @unchecked Sendable {
    let reader: @Sendable (UInt64, Int) -> Data?
    init(reader: @escaping @Sendable (UInt64, Int) -> Data?) {
        self.reader = reader
    }
}

private func xrmSwiftStreamRead(
    userData: UnsafeMutableRawPointer?,
    offset: UInt64,
    dst: UnsafeMutablePointer<UInt8>?,
    len: Int
) -> Int {
    guard let userData, let dst, len > 0 else { return 0 }
    let ctx = Unmanaged<XrmStreamContext>.fromOpaque(userData).takeUnretainedValue()
    guard let data = ctx.reader(offset, len), data.count >= len else { return 0 }
    data.copyBytes(to: dst, count: len)
    return len
}

private func xrmSwiftStreamClose(userData: UnsafeMutableRawPointer?) {
    guard let userData else { return }
    Unmanaged<XrmStreamContext>.fromOpaque(userData).release()
}

/// Safe Swift 6 RAII wrapper around an uncompressed `.xrm` spatial cinema pack.
public final class XrmPack: @unchecked Sendable {
    internal let raw: OpaquePointer
    private let ownedBuffer: UnsafeMutableRawPointer?

    public init(filePath: String) throws {
        var err = XRM_OK
        guard let ptr = xrm_pack_open_file(filePath, &err), err == XRM_OK else {
            throw XrmKitError.openFailed(err.rawValue)
        }
        self.raw = ptr
        self.ownedBuffer = nil
    }

    public init(data: Data) throws {
        let count = data.count
        let buf = UnsafeMutableRawPointer.allocate(byteCount: max(1, count), alignment: 8)
        data.withUnsafeBytes { rawBytes in
            if let base = rawBytes.baseAddress, count > 0 {
                buf.copyMemory(from: base, byteCount: count)
            }
        }
        var err = XRM_OK
        guard let ptr = xrm_pack_open_memory(buf.assumingMemoryBound(to: UInt8.self), count, &err),
              err == XRM_OK else {
            buf.deallocate()
            throw XrmKitError.openFailed(err.rawValue)
        }
        self.raw = ptr
        self.ownedBuffer = buf
    }

    /// Open a `.xrm` container backed by an arbitrary byte-range reader (e.g. HTTP `Range` requests).
    /// Only EOCD + Central Directory + manifest/tracks/chunks are fetched on open; `.glb`/`.usdz`/`.spz`
    /// assets are streamed on demand via `entryData(named:)`.
    public init(streamSize: UInt64, readRange: @escaping @Sendable (UInt64, Int) -> Data?) throws {
        let ctx = XrmStreamContext(reader: readRange)
        let opaque = Unmanaged.passRetained(ctx).toOpaque()
        var err = XRM_OK
        guard let ptr = xrm_pack_open_stream(
            streamSize,
            xrmSwiftStreamRead,
            xrmSwiftStreamClose,
            opaque,
            &err
        ), err == XRM_OK else {
            throw XrmKitError.openFailed(err.rawValue)
        }
        self.raw = ptr
        self.ownedBuffer = nil
    }

    /// Open a remote `.xrm` pack over HTTP/HTTPS using `HEAD` + `Range: bytes=start-end` streaming.
    public convenience init(remoteURL: URL, session: URLSession = .shared) throws {
        var headReq = URLRequest(url: remoteURL)
        headReq.httpMethod = "HEAD"
        let sem = DispatchSemaphore(value: 0)
        final class HeadBox: @unchecked Sendable {
            var length: Int64 = -1
            var errMsg: String?
        }
        let box = HeadBox()
        session.dataTask(with: headReq) { _, resp, err in
            if let err {
                box.errMsg = err.localizedDescription
            } else if let http = resp as? HTTPURLResponse, (200...299).contains(http.statusCode) {
                box.length = http.expectedContentLength
                if box.length <= 0, let cl = http.value(forHTTPHeaderField: "Content-Length"), let parsed = Int64(cl) {
                    box.length = parsed
                }
            } else {
                box.errMsg = "Unexpected HTTP status for HEAD \(remoteURL.absoluteString)"
            }
            sem.signal()
        }.resume()
        sem.wait()

        if let msg = box.errMsg {
            throw XrmKitError.remoteHeaderFailed(msg)
        }
        guard box.length >= 22 else {
            throw XrmKitError.remoteHeaderFailed("Missing or invalid Content-Length (\(box.length))")
        }

        try self.init(streamSize: UInt64(box.length)) { offset, length in
            guard length > 0 else { return Data() }
            var req = URLRequest(url: remoteURL)
            req.setValue("bytes=\(offset)-\(offset + UInt64(length) - 1)", forHTTPHeaderField: "Range")
            let rsem = DispatchSemaphore(value: 0)
            final class RangeBox: @unchecked Sendable { var data: Data? }
            let rbox = RangeBox()
            session.dataTask(with: req) { data, resp, _ in
                if let http = resp as? HTTPURLResponse,
                   (http.statusCode == 206 || http.statusCode == 200),
                   let data {
                    if http.statusCode == 200 && data.count >= Int(offset) + length {
                        let start = Int(offset)
                        rbox.data = data.subdata(in: start..<(start + length))
                    } else if data.count >= length {
                        rbox.data = data
                    }
                }
                rsem.signal()
            }.resume()
            rsem.wait()
            return rbox.data
        }
    }

    deinit {
        xrm_pack_close(raw)
        ownedBuffer?.deallocate()
    }

    public var info: xrm_pack_info_t {
        var out = xrm_pack_info_t()
        _ = xrm_pack_get_info(raw, &out)
        return out
    }

    /// Asset URIs declared in `preload_assets` (e.g. `.spz` worlds & `.glb`/`.usdz` props) for async preloading.
    public var preloadAssetURIs: [String] {
        let count = info.preload_asset_count
        var out: [String] = []
        out.reserveCapacity(Int(count))
        for i in 0..<count {
            if let cstr = xrm_pack_get_preload_uri(raw, i) {
                out.append(String(cString: cstr))
            }
        }
        return out
    }

    /// Zero-copy read of an embedded asset inside the `.xrm` archive (e.g., `assets/visionos/hero.usdz`).
    /// For stream-backed packs, fetches the exact entry byte range on demand and caches it for the pack lifetime.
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

    /// Owned `Data` copy of an embedded asset (safe to retain beyond pack lifetime).
    public func entryDataCopy(named path: String) throws -> Data {
        var ptr: UnsafePointer<UInt8>?
        var size: Int = 0
        let err = xrm_pack_get_entry(raw, path, &ptr, &size)
        guard err == XRM_OK, let validPtr = ptr else {
            throw XrmKitError.entryNotFound(path)
        }
        return Data(bytes: validPtr, count: size)
    }

    /// Query the exact uncompressed byte range `[offset, offset+size)` of an entry inside the `.xrm` container.
    public func entryRange(named path: String) throws -> (offset: UInt64, size: Int) {
        var offset: UInt64 = 0
        var size: Int = 0
        let err = xrm_pack_get_entry_range(raw, path, &offset, &size)
        guard err == XRM_OK else {
            throw XrmKitError.entryNotFound(path)
        }
        return (offset, size)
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

    public func syncStatus(deviceTimeMs: Double) -> XrmSyncStatus {
        var status = xrm_sync_status_t()
        xrm_engine_get_sync_status(raw, deviceTimeMs, &status)
        return XrmSyncStatus(cStatus: status)
    }

    public func resetSync() {
        xrm_engine_reset_sync(raw)
    }

    public func tick(deviceTimeMs: Double) -> xrm_frame_output_t {
        var frame = xrm_frame_output_t()
        xrm_engine_tick(raw, deviceTimeMs, &frame)
        return frame
    }

    /// Swift-idiomatic v1.1 frame evaluation returning strongly typed lighting & active spatial events.
    public func tickFrame(deviceTimeMs: Double) -> XrmFrameOutput {
        XrmFrameOutput(cFrame: tick(deviceTimeMs: deviceTimeMs))
    }
}
