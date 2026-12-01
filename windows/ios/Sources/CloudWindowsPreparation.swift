// SPDX-License-Identifier: GPL-2.0-or-later
import Combine
import Foundation
import SwiftUI

@MainActor
final class CloudDiskBuilder: ObservableObject {
    @Published private(set) var busy = false
    @Published private(set) var status = "No preparation requested."
    @Published private(set) var runURL: URL?
    @Published private(set) var artifactURL: URL?
    private var watcher: Task<Void, Never>?
    private let session: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.httpCookieStorage = nil
        config.urlCredentialStorage = nil
        config.timeoutIntervalForRequest = 30
        return URLSession(configuration: config)
    }()
    private func api(_ path: String, token: String, method: String = "GET", body: [String: Any]? = nil) async throws -> [String: Any] {
        guard let url = URL(string: "https://api.github.com" + path), url.host == "api.github.com" else { throw SetupFailure("Invalid GitHub API address.") }
        var request = URLRequest(url: url)
        request.httpMethod = method
        request.setValue("Bearer " + token, forHTTPHeaderField: "Authorization")
        request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        request.setValue("2022-11-28", forHTTPHeaderField: "X-GitHub-Api-Version")
        if let body {
            request.setValue("application/json", forHTTPHeaderField: "Content-Type")
            request.httpBody = try JSONSerialization.data(withJSONObject: body)
        }
        let (data, response) = try await session.data(for: request)
        guard let code = (response as? HTTPURLResponse)?.statusCode, (200...299).contains(code) else {
            throw SetupFailure("GitHub HTTP \((response as? HTTPURLResponse)?.statusCode ?? 0). Check token permissions, repository access, and remake branch/workflow availability. No credentials are included in this error.")
        }
        if data.isEmpty { return [:] }
        guard let json = try JSONSerialization.jsonObject(with: data) as? [String: Any] else { throw SetupFailure("Unexpected GitHub response.") }
        return json
    }
    func stopWatching() {
        watcher?.cancel()
        status = "Stopped watching locally. A dispatched GitHub job continues; manage or cancel it on its run page."
    }
    func start(repository: String, iso: String, checksum: String, token: String) {
        guard !busy else { return }
        let parts = repository.split(separator: "/", omittingEmptySubsequences: false)
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")
        guard parts.count == 2, parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." && String($0).rangeOfCharacter(from: allowed.inverted) == nil }),
              let media = URL(string: iso), media.scheme == "https", media.user == nil, media.password == nil,
              let host = media.host?.lowercased(), host.hasSuffix(".microsoft.com") || host.hasSuffix(".windowsupdate.com"),
              checksum.count == 64, checksum.allSatisfy({ $0.isASCII && $0.isHexDigit }), !token.isEmpty else {
            status = "Enter owner/repository, a direct HTTPS Microsoft ARM64 ISO URL, its SHA-256, and your repository-scoped token."
            return
        }
        busy = true; runURL = nil; artifactURL = nil
        watcher = Task {
            defer { busy = false; watcher = nil }
            do {
                let base = "/repos/\(repository)"
                status = "Checking private repository access…"
                let repo = try await api(base, token: token)
                guard repo["private"] as? Bool == true else { throw SetupFailure("Preparation requires a private repository. Windows media will not be published into a public repository.") }
                let requestID = UUID().uuidString
                status = "Requesting private Windows disk preparation…"
                _ = try await api(base + "/actions/workflows/build-henge.yml/dispatches", token: token, method: "POST", body: ["ref": "remake/windows-first", "inputs": ["windows_iso_url": iso, "windows_iso_sha256": checksum.lowercased(), "build_request_id": requestID]])
                var selected: [String: Any]?
                for _ in 0..<24 {
                    try await Task.sleep(nanoseconds: 5_000_000_000)
                    let response = try await api(base + "/actions/workflows/build-henge.yml/runs?event=workflow_dispatch&branch=remake%2Fwindows-first&per_page=20", token: token)
                    selected = (response["workflow_runs"] as? [[String: Any]])?.first { ($0["display_title"] as? String)?.contains(requestID) == true }
                    if selected != nil { break }
                }
                guard let selected, let id = selected["id"] as? Int, let page = selected["html_url"] as? String,
                      let pageURL = URL(string: page), pageURL.host == "github.com" else {
                    throw SetupFailure("Request accepted but run not found yet. Check Actions before submitting again.")
                }
                runURL = pageURL
                for _ in 0..<360 {
                    try Task.checkCancellation()
                    let run = try await api(base + "/actions/runs/\(id)", token: token)
                    let phase = run["status"] as? String ?? "unknown"
                    status = "GitHub: \(phase). Preparing Windows can take tens of minutes; inspect the run for detailed progress."
                    if phase == "completed" {
                        guard run["conclusion"] as? String == "success" else { throw SetupFailure("Preparation failed. Open the run for the actual ISO, architecture, DISM, or storage error. No working Windows disk is claimed.") }
                        let assets = try await api(base + "/actions/runs/\(id)/artifacts", token: token)
                        guard let output = (assets["artifacts"] as? [[String: Any]])?.first(where: { ($0["name"] as? String)?.hasPrefix("Lintel-Windows-disk-") == true }),
                              let artifactID = output["id"] as? Int else { throw SetupFailure("Disk artifact not found. Inspect the run.") }
                        artifactURL = URL(string: page + "/artifacts/\(artifactID)")
                        status = "Download the disk ZIP in your signed-in browser, extract it in Files, then import windows11.hvsparse. Offline provisioning is not a verified Windows boot."
                        return
                    }
                    try await Task.sleep(nanoseconds: 15_000_000_000)
                }
                status = "Stopped watching after 90 minutes. The cloud job may still be running; check its run page."
            } catch is CancellationError { }
            catch { status = error.localizedDescription }
            // Token stays in this operation's memory; never preferences, files, logs or cloud inputs.
        }
    }
}

struct CloudWindowsPreparation: View {
    @StateObject private var builder = CloudDiskBuilder()
    @State private var repo = "romaniansv-dot/Lintel"
    @State private var iso = ""
    @State private var checksum = ""
    @State private var token = ""
    @State private var confirm = false
    var body: some View {
        Form {
            Section {
                Text("Prepare Windows without a Mac.").font(.title2.bold())
                Text("Experimental: a private GitHub Windows runner downloads your Microsoft ARM64 ISO, applies Windows to a virtual disk and prepares its boot files. No activated image, license or default administrator is provided.")
                Text("Not yet tested end-to-end with real media. Requires at least 40 GB free runner storage; a standard runner may be too small. Actions minutes and artifact storage count toward your GitHub plan.").font(.footnote).foregroundStyle(.secondary)
            }
            Section("Private repository") {
                TextField("owner/repository", text: $repo).textInputAutocapitalization(.never).autocorrectionDisabled()
                SecureField("Restricted GitHub token", text: $token).textInputAutocapitalization(.never).autocorrectionDisabled()
                Text("Use a token scoped to your private repository: Actions read/write and metadata read. Enter it only here, never in chat. It is held in memory for this operation, not saved in preferences, diagnostics or workflow inputs.").font(.footnote).foregroundStyle(.secondary)
                Link("Create a restricted token", destination: URL(string: "https://github.com/settings/personal-access-tokens/new")!)
            }.disabled(builder.busy)
            Section("Your Microsoft ISO") {
                TextField("Direct Microsoft ARM64 ISO URL", text: $iso).keyboardType(.URL).textInputAutocapitalization(.never).autocorrectionDisabled()
                TextField("ISO SHA-256 from Microsoft", text: $checksum).textInputAutocapitalization(.never).autocorrectionDisabled()
                Text("Use the actual file URL, not the download landing page. Links expire. GitHub receives this URL and hash as inputs; never include credentials or a product key.").font(.footnote).foregroundStyle(.secondary)
                Button("Prepare my Windows disk", systemImage: "cloud") { confirm = true }.frame(minHeight: 44)
                    .disabled(token.isEmpty || iso.isEmpty || checksum.count != 64 || builder.busy)
            }.disabled(builder.busy)
            Section("Progress") {
                if builder.busy { ProgressView() }
                Text(builder.status).textSelection(.enabled)
                if let url = builder.runURL { Link("Open private GitHub run", destination: url).frame(minHeight: 44) }
                if let url = builder.artifactURL { Link("Download disk ZIP", destination: url).frame(minHeight: 44) }
                if builder.busy { Button("Stop watching on this device", role: .destructive) { builder.stopWatching() }.frame(minHeight: 44) }
            }
            Section("After downloading") {
                Text("Tap the ZIP in Files to extract it. Return to setup → Import files → windows11.hvsparse. Only one disk format is required. Leave room for the 64 GB logical guest disk when unpacking; physical use depends on sparsity and guest writes.")
                Text("Private repository readers can access artifacts, which expire after 3 days. Browser sign-in may be required. iOS can suspend status watching, but the cloud job continues.").font(.footnote).foregroundStyle(.secondary)
            }
        }.navigationTitle("Prepare in GitHub")
        .onDisappear { token = "" }
        .confirmationDialog("Prepare Windows in private GitHub Actions?", isPresented: $confirm, titleVisibility: .visible) {
            Button("Start private preparation") {
                builder.start(repository: repo, iso: iso, checksum: checksum.trimmingCharacters(in: .whitespacesAndNewlines), token: token)
                token = ""
            }
        } message: {
            Text("The ISO URL and hash go to the repository you entered. Its readers may access the disk. Your token goes only to api.github.com. Actions usage may count toward your plan. This does not activate Windows or prove it boots in Lintel.")
        }
    }
}