// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "xrm-format",
    platforms: [
        .macOS(.v14),
        .visionOS(.v2),
        .iOS(.v17)
    ],
    products: [
        .library(name: "CXrmCore", targets: ["CXrmCore"]),
        .library(name: "XrmKit", targets: ["XrmKit"])
    ],
    targets: [
        .target(
            name: "CXrmCore",
            path: "core",
            sources: ["src"],
            publicHeadersPath: "include",
            cxxSettings: [
                .headerSearchPath("src"),
                .unsafeFlags(["-std=c++20"])
            ]
        ),
        .target(
            name: "XrmKit",
            dependencies: ["CXrmCore"],
            path: "swift/XrmKit"
        ),
        .executableTarget(
            name: "xrm-swift-smoke",
            dependencies: ["XrmKit", "CXrmCore"],
            path: "swift/XrmSmoke"
        )
    ],
    cxxLanguageStandard: .cxx20
)
