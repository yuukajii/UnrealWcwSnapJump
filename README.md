# WcwSnapJump (Beta) — Unreal Engine Visual Scene Snapshot, HTML Telemetry Catalog & Instant Jump Plugin

**Language / 言語**: **[English](#english) | [日本語](#日本語)**

**Version**: `0.3.0 (Beta)` | **License**: MIT License | **Supported Unreal Engine**: UE 5.6 – 5.8+

**Platforms**: Windows, PS5, Xbox Series X|S, Nintendo Switch / Switch 2 | **Created by**: [WinterCrownWORKS](https://winter-crown-works.com)

![Standalone HTML Telemetry Catalog EN](Doc/images/HtmlReport_Catalog_EN.jpg)

## English

> **Beta Release Notice (`v0.3.0` Beta)**
>
> This plugin is currently released as **`v0.3.0` Beta** (`"IsBetaVersion": true` in `WcwSnapJump.uplugin`). New in `v0.3.0`: **Standalone HTML Telemetry Catalog (`Saved/WcwSnapJumpReport/index.html`)**—exported automatically alongside DataTable builds or in 1 click via **`Export HTML Report`** with GPU/VRAM sorting, Top-10 GPU Pass filtering, inline Lazy Detail Rows, 2-shot Before/After diff comparison, CSV export, and instant `Japanese | English` switching—plus a **`127.0.0.1` Instant-ACK Editor Jump Bridge** that jumps straight from your browser into Unreal Editor (routing active PIE sessions through your Title's `UWcwSnapJumpHandler`, opening verified `.umap` packages across maps with dirty-package save protection in non-PIE Editor, and falling back to `Copy Cmd` for custom logical stage loaders). Also moved the Editor menu entry to **`Tools -> Wcw SnapJump Viewer`**. Includes all `v0.2.2`, `v0.2.1`, and `v0.2.0` features.

`WcwSnapJump` is an Unreal Engine C++ and Blueprint plugin that embeds **world coordinates, active levels, capture platform & GPU hardware info, frame telemetry (Stat Unit / GPU Top 10 / Memory), and custom title event or cutscene states** directly inside a lightweight PNG file (via a custom `WcwSnapJump` `tEXt` chunk right after `IHDR`). It enables offline browser triage, thumbnail browsing, direct Redmine ticket creation, and one-click / one-button scene teleportation across **Web Browser (`index.html`), Unreal Editor, PIE, and packaged console/PC builds**.

* **PDF Manual (English)**: [`Doc/WcwSnapJump_Documentation_EN.pdf`](Doc/WcwSnapJump_Documentation_EN.pdf)
* **PDF Manual (Japanese)**: [`Doc/WcwSnapJump_Documentation.pdf`](Doc/WcwSnapJump_Documentation.pdf)

### Role-Based Workflow (Who Needs Unreal Engine vs. Browser Only?)

| Role | Required Environment | Primary Workflow |
| ----- | ----- | ----- |
| **PM / Lead / QA / Reviewer** | **Web Browser Only** *(No UE install or launch required)* | Double-click `WcwSnapJumpReport/index.html` (`file://` direct open, zero web server) on a shared folder/NAS to sort GPU & RAM spikes, inspect Top-10 GPU passes & `CustomTitleTags`, compare Before/After deltas, and export CSV. |
| **Artist / Level Designer / Engineer** | **Unreal Editor + Browser** | Click **`Jump`** on any row in `index.html` (or in `Tools -> Wcw SnapJump Viewer`) to instantly teleport your running UE Editor viewport or active PIE session via `127.0.0.1`, or post Redmine issues with `.png`/`.json` auto-attached. |
| **QA / Console Tester** | **Packaged Build / Console DevKit / PIE** | Run `Wcw.SnapJump.Shot [Tag]` to record lightweight metadata-embedded PNGs, or open `Wcw.SnapJump.ToggleMenu` with a gamepad to jump across pre-cooked and newly captured locations on PS5 / XSX / Switch / Switch 2 / PC. |

### Demonstration Videos (YouTube — Captured in UE 5.8 `CitySample`)

| Demo Part | Key Workflow Shown | YouTube Link |
| ----- | ----- | ----- |
| **1. PIE Capture & Jump** (`Shot & Jump` / 29s) | Capturing snapshots with `Wcw.SnapJump.Shot` in PIE and jumping across locations from the left-half overlay menu | [https://www.youtube.com/watch?v=\_9tkhtKsjqI](https://www.youtube.com/watch?v=_9tkhtKsjqI) |
| **2. Editor Viewer & Asset Build** (`EditorCheck` / 32s) | Comparing GPU load in `Wcw SnapJump Viewer`, 1-click Editor camera jump, and automated `DT_WcwSnapJump` baking | [https://www.youtube.com/watch?v=7EHGRMnf3EI](https://www.youtube.com/watch?v=7EHGRMnf3EI) |
| **3. Packaged Build Jump** (`Packaged Build` / 36s) | Capturing live snapshots in a packaged build, unified listing with pre-cooked DataTable rows, and gamepad scene jumping | [https://www.youtube.com/watch?v=lxPwkk5PGUg](https://www.youtube.com/watch?v=lxPwkk5PGUg) |
| **4. Direct Redmine Ticket Post** (`v0.2.0` / 46s) | Selecting Tracker, Category, Assignee & Parent Issue in `Wcw SnapJump Viewer`, posting with `.png`/`.json` attached, and opening in browser | [https://www.youtube.com/watch?v=aGKkPdFA2VY](https://www.youtube.com/watch?v=aGKkPdFA2VY) |
| **5. Standalone HTML Catalog & Editor Jump** (`v0.3.0` / 1m47s) | Exporting `index.html`, instant `日本語 \| EN` toggle, inline Lazy Detail Row, 2-shot Before/After delta comparison, and cross-map 1-click `Jump` into UE 5.8 | [https://www.youtube.com/watch?v=GBZN3e\_Nimk](https://www.youtube.com/watch?v=GBZN3e_Nimk) |

### Key Features

* **Self-Contained PNG Metadata & Hardware Telemetry (`FWcwSnapJumpSerializer` / `FWcwEnvironmentSnapshot`)**
  * Embeds serialized JSON into a custom `WcwSnapJump` `tEXt` chunk right after `IHDR` inside an aspect-preserved lightweight PNG (`512px` max edge by default; `512x288` for 16:9), plus an optional plain-text `.json` sidecar.
  * Automatically records **capture platform (`Windows` / `PS5` / `XSX` / `Switch`), build environment (`Editor/PIE` vs `Packaged`), GPU adapter & driver version, CPU brand, RHI (`D3D12` / `Vulkan`), and viewport resolution** alongside transform and GPU/memory stats.
* **Standalone HTML Telemetry Catalog & `127.0.0.1` Instant-ACK Editor Jump Bridge (`v0.3.0` — Editor-Isolated)**
  * Click **`Export HTML Report`** in `Tools -> Wcw SnapJump Viewer` (or run **`Build DataTable (For Package)`**, which auto-refreshes the catalog by default) to generate a server-free, `file://` direct-open report under `Saved/WcwSnapJumpReport/index.html` (`snapjump_catalog.js` + incremental `320px` JPEG `thumbs/`).
  * Triage hundreds of multi-platform captures offline: sort by **GPU ms, Frame ms, Game/Draw ms, DrawCalls, Primitives, or RAM/VRAM**, filter by **Platform (`PS5` / `Switch` / `Switch2` / `XSX` / `Windows`), 60/30 FPS budget overruns, Top-10 GPU Pass name, `CustomTitleTags`, or Redmine status**, click any row to expand **inline Lazy Detail Rows** (auto-parsing `CustomJsonPayload` keys), pin any two snapshots for **side-by-side Before/After delta comparison**, and export filtered views to CSV.
  * When Unreal Editor is open on the same PC, the HTML catalog automatically connects to `FWcwSnapJumpEditorBridge` (`127.0.0.1:48741..48755`, single-packet JSONP Instant-ACK, disabled in Commandlets and absent from packaged ROMs): clicking **`Jump`** routes active PIE sessions to `UWcwSnapJumpSubsystem` (preserving custom stage loaders), opens verified `.umap` packages across maps with `SaveDirtyPackages` protection in non-PIE Editor, and falls back to copying `Wcw.SnapJump.JumpFile "<File.png>"` when a Title uses custom logical stage names (`UWcwSnapJumpHandler::CanExecuteEditorViewportJump`).
* **Editor Telemetry Comparison & Jump Viewer (`Tools -> Wcw SnapJump Viewer`)**
  * Open `Tools -> Wcw SnapJump Viewer` (`WCW Tools` section) to compare **Platform / GPU**, FPS, frame time, GPU ms, #1 GPU bottleneck pass, and RAM usage side by side. Clicking a thumbnail **instantly moves the Editor Perspective camera** (or triggers a runtime jump during PIE).
* **Direct Redmine Ticket Creation in Editor (`v0.2.0+` — Editor-Isolated)**
  * Post tickets (or child tickets under a parent issue) directly from the **`Redmine Ticket Post`** tab in `Wcw SnapJump Viewer` with automatic `.png` and `.json` binary attachment (`POST /uploads.json` + `POST /issues.json`).
  * Team connection URL & parent ticket presets live in `Config/DefaultEditor.ini`, while each user's personal `X-Redmine-API-Key` (compatible with 2FA-enabled Redmine accounts) is stored strictly in local `Saved/Config/` (`EditorPerProjectUserSettings.ini`), preventing accidental Git/Perforce commits.
* **One-Click Asset Pipeline & Console/Gamepad Runtime Overlay (`UWcwSnapJumpBrowserWidget`)**
  * Clicking **`Build DataTable (For Package)`** imports all PNGs as persistent UI `UTexture2D` assets under `<DataTableFolder>/CustomScreenShot/`, saves `.uasset` files to disk, updates `Config/DefaultGame.ini`, registers `DirectoriesToAlwaysCook`, and refreshes the HTML catalog.
  * Left-half runtime overlay applies `FInputModeUIOnly` + priority-0 `IInputProcessor` + per-frame focus enforcement, following Switch / Switch 2 (Right `A` = Accept, Bottom `B` = Back) and PS5 / Xbox / PC conventions via `EKeys::Virtual_Accept`.
* **Non-Destructive Title-Side Customization (`UWcwSnapJumpHandler`)**
  * Subclass in C++ or Blueprint to customize stat/GPU gathering, record quest flags or cutscene timestamps, format UI text, declare custom Redmine UI controls, guard non-PIE jumps (`CanExecuteEditorViewportJump`), and hook into custom async stage loaders without modifying plugin source files.

### Default Embedded Metadata Fields (`FWcwSnapJumpData`)

| Category | Struct / Primary Fields | Example Recorded Values |
| ----- | ----- | ----- |
| **Identity & Timestamp** | `CaptureTag`, `Timestamp`, `SourceFilePath` | `"ConsoleSnap"`, `"2026-12-26T15:16:57.469Z"` |
| **Platform & Hardware** (`FWcwEnvironmentSnapshot`) | `PlatformName`, `BuildEnvironment`, `GpuAdapterName`, `GpuDriverVersion`, `CpuBrand`, `RhiName`, `ViewportResolution` | `Windows` / `PS5` / `Switch`, `Development (Editor/PIE)` / `Development (Packaged)`, `NVIDIA GeForce RTX 4060 Ti`, `D3D12`, `1920x1080` |
| **Level & Transform** | `LevelName`, `LevelPackageName`, `LoadedStreamingLevels`, `CharacterLocation` / `Rotation`, `ControlRotation`, `CameraLocation` / `Rotation` / `FOV` | Persistent level path, loaded streaming sublevels, Pawn transform, control rotation, camera transform & FOV |
| **Frame Timing (`stat unit`)** (`FWcwStatSnapshot`) | `FPS`, `FrameTimeMs`, `GameThreadTimeMs`, `RenderThreadTimeMs`, `GpuTimeMs`, `RhiThreadTimeMs`, `DrawCalls`, `PrimitivesDrawn` | `27.68 FPS`, Frame `36.13 ms`, GT `33.55 ms`, GPU `14.18 ms`, DrawCalls `930` |
| **Memory Usage** (`FWcwMemorySnapshot`) | `UsedPhysicalMemoryMB`, `PeakPhysicalMemoryMB`, `UsedVirtualMemoryMB`, `AvailablePhysicalMemoryMB`, `TextureMemoryUsedMB`, `RenderTargetMemoryUsedMB` | Process physical/peak/virtual/available RAM and Texture/RT VRAM (MB) |
| **Top GPU Bottlenecks** (`TArray<FWcwGpuPassEntry>`) | `GpuTop10Passes` (`PassName`, `DurationMs`, `PercentageOfFrame`) | Top N passes (default 10) with GPU duration (ms) and frame share (%) |
| **Title Custom Data** | `CustomTitleTags` (`TMap<FString, FString>`), `CustomJsonPayload` (`FString`) | Quest/event step IDs, Pawn class, sun angle, custom `USTRUCT` JSON |

### Repository Directory Structure

Place `WcwSnapJump` under `Plugins/WcwSnapJump/` in your Unreal project. Files inside `Doc/` and `WcwSnapJumpEditor` (HTTP / Sockets / Slate Editor UI) are excluded from packaged builds, adding zero size overhead to shipped ROMs.

```text
WcwSnapJump/
├── WcwSnapJump.uplugin                 # Plugin descriptor (v0.3.0 Beta / Runtime + Editor)
├── LICENSE                             # MIT License
├── Doc/                                # PDF manuals (EN/JA) & documentation screenshots
│   ├── WcwSnapJump_Documentation_EN.pdf
│   ├── WcwSnapJump_Documentation.pdf
│   └── images/
├── Samples/                            # Optional Title Override sample plugin (UE 5.8 CitySample)
│   └── WcwSnapJumpCityTest_Plugin.zip
├── README.md                           # Single bilingual repository documentation (EN | JA)
└── Source/
    ├── WcwSnapJump/                    # Runtime module (Windows, Console & Packaged — zero HTTP/Socket/Editor dep)
    └── WcwSnapJumpEditor/              # Editor-only Viewer, HTML Exporter, 127.0.0.1 Bridge, DataTable Baker & Redmine Client
```

### Quick Start, Standalone HTML Catalog, Redmine & Runtime Workflow

#### 1. Installation & Capturing Snapshots (`.png` + `.json` Pair)

1. Extract `WcwSnapJump` into `YourProject/Plugins/WcwSnapJump/` and compile your project.
2. Run `Wcw.SnapJump.Shot [OptionalTag]` in the console (or `UWcwSnapJumpLibrary::CaptureWcwSnap(this, TEXT("MyTag"))` in Blueprint/C++) during PIE, Standalone, or on a Console/PC packaged build.
3. Paired `.png` (self-contained binary `tEXt` metadata) and `.json` sidecar files are saved to `Saved/Screenshots/<Platform>/WcwSnapJump/`.

![PIE Console Capture](Doc/images/PIE_ConsoleCommand.jpg)

#### 2. Standalone HTML Telemetry Catalog & `127.0.0.1` Editor Jump (`v0.3.0` — [Video Demo](https://www.youtube.com/watch?v=GBZN3e_Nimk))

1. Open **`Tools -> Wcw SnapJump Viewer`** and click **`Export HTML Report`** (or click **`Build DataTable (For Package)`**, which refreshes the HTML catalog automatically when `bExportHtmlOnDataTableBuild` is enabled in `Project Settings -> Extension -> Wcw Snap Jump (HTML)`).
2. `Saved/WcwSnapJumpReport/` contains `index.html`, `snapjump_catalog.js`, and lightweight `320px` JPEG `thumbs/`—double-click `index.html` directly (`file://`) on any PC with zero web server required.
3. Click any table row to expand the **inline Lazy Detail Row** (or click **`Detail`** / thumbnail for the large lightbox modal), check any 2 rows to open **Before / After Telemetry Comparison**, and click **`Jump`** to teleport your running Unreal Editor (`127.0.0.1:48741..48755`).

![Tools Menu Wcw SnapJump Viewer](Doc/images/Editor_ToolsMenu.jpg)

![Editor SnapJump Viewer v0.3.0](Doc/images/Editor_TabDisplay.jpg)

![HTML Report & Editor Bridge Project Settings](Doc/images/Editor_HtmlSettings.jpg)

![HTML Output Folder](Doc/images/HtmlReport_OutputFolder.jpg)

![Before After Telemetry Comparison](Doc/images/HtmlReport_CompareDiff.jpg)

#### 3. Posting Tickets Directly to Redmine (`v0.2.0+` — [Video Demo](https://www.youtube.com/watch?v=aGKkPdFA2VY))

1. Enable **REST web service** in Redmine (`Administration -> Settings -> API`).
2. Open `Project Settings -> Extension -> Wcw Snap Jump (Redmine Project)` (or click **`Redmine Settings...`**) and paste your project URL into **`Paste Full Project URL (Auto-Split)`**.
3. In the **`Redmine Ticket Post`** tab, paste your personal API key from Redmine `/my/account` and click **`Test & Save Local`** (stored strictly in local `Saved/Config/`, never committed to VCS).
4. Select a snapshot, pick Tracker / Category / Assignee / Parent Issue, and click **`Post Ticket to Redmine`**. Both `.png` and `.json` are uploaded automatically, and `#IssueID` links appear in both the Editor Viewer and the HTML Catalog.

![Redmine Project Settings](Doc/images/Editor_RedmineSettings.jpg)

![Editor Redmine Ticket Post Tab](Doc/images/Editor_RedminePost.jpg)

![Posted Redmine Ticket in Browser](Doc/images/Redmine_PostedTicket.jpg)

#### 4. Packaged Build Baking & Console Runtime Overlay

1. In `Tools -> Wcw SnapJump Viewer`, click **`Build DataTable (For Package)`** to generate `/Game/WcwSnapJump/DT_WcwSnapJump` and `CustomScreenShot/T_WcwSnap_*.uasset`, save `.uasset` files to disk, register `DefaultGame.ini` + `DirectoriesToAlwaysCook`, and refresh `Saved/WcwSnapJumpReport/index.html`.
2. In-game, run `Wcw.SnapJump.ToggleMenu` (or `r.Wcw.SnapJump.Menu 1`) to open the gamepad-ready left-half overlay ([PIE Demo](https://www.youtube.com/watch?v=_9tkhtKsjqI) | [Packaged Demo](https://www.youtube.com/watch?v=lxPwkk5PGUg)).

![Generated DataTable and CustomScreenShot Assets](Doc/images/Editor_DataTable.jpg)

![Package Runtime Menu Before Jump](Doc/images/Pakage_BeforeJump.jpg)

![Package Runtime After Jump](Doc/images/Pakage_AfterJump.jpg)

| Action | Controller (Gamepad) | Keyboard / Mouse |
| ----- | ----- | ----- |
| **Select Up / Down (Auto-scroll)** | `D-Pad Up / Down` or `Left Stick Up / Down` | `Up` / `Down` keys, or click row text |
| **Fast Page Step (5 Rows)** | `LB` / `RB` (`L1` / `R1` / `L` / `R`) | `PageUp` / `PageDown` (`Home` / `End`) |
| **Scroll Detail Report** | `Right Stick Up / Down` (smooth analog scroll) | Mouse wheel over detail pane |
| **Jump to Selected Scene** | **Accept Button** (Switch: Right `A` / PS & Xbox: Bottom `Cross` & `A`) | `Enter` / `Space`, or **click thumbnail** |
| **Close Menu** | **Back Button** (Switch: Bottom `B` / PS & Xbox: Right `Circle` & `B`) | `Escape`, or click `Close` button |

### Console Commands, CVars & Project Settings Reference

| Name | Type / Default | Description |
| ----- | ----- | ----- |
| `Wcw.SnapJump.Shot [Tag]` | Command | Captures a lightweight PNG and embeds hardware, transform, and stat metadata. |
| `Wcw.SnapJump.ToggleMenu` | Command | Toggles the left-half runtime browser overlay. |
| `Wcw.SnapJump.JumpFile <File.png>` | Command | Jumps directly using a specified PNG filename in `Saved/Screenshots/<Platform>/WcwSnapJump/`. |
| `r.Wcw.SnapJump.Menu` | CVar (`0`) | `1` opens the runtime overlay menu; `0` closes it. |
| `r.Wcw.SnapJump.FontScale` | CVar (`1.0`) | Dynamically scales runtime menu font size (`0.5` – `3.0`). |
| `r.Wcw.SnapJump.Resolution` | CVar (`0`) | Overrides max pixel edge for saved PNGs (`0` uses Project Settings). |
| `r.Wcw.SnapJump.ShowUI` | CVar (`0`) | `1` includes Slate/UMG UI widgets in captured screenshots. |
| `r.Wcw.SnapJump.Enable` | CVar (`1`) | Master runtime toggle; `0` disables snapshot capture. |
| `bEnableEditorJumpBridge` | HTML Setting (`true`) | Enables the `127.0.0.1` loopback Editor Jump Bridge (`48741..48755`; auto-disabled in Commandlets). |
| `bAllowCrossMapLoadInNonPieEditor` | HTML Setting (`true`) | Verifies target `.umap` existence, prompts to save dirty packages, loads the map, and teleports the Editor camera in non-PIE mode. |
| `bExportHtmlOnDataTableBuild` | HTML Setting (`true`) | Automatically exports/updates `Saved/WcwSnapJumpReport/index.html` whenever `Build DataTable (For Package)` runs. |
| `bGenerateJpegThumbnails` / `bBundleFullResPngsInReport` | HTML Setting (`true` / `false`) | Generates lightweight `320px` JPEG `thumbs/` for sharing; optionally copies full-res `.png` files into `images/` when `bBundleFullResPngsInReport` is enabled. |
| `bAutoRestoreStreamingLevels` / `bBlockOnStreamLevelLoadForJump` | Runtime Setting (`true`) | Restores recorded `StreamLevel`s (stripping `UEDPIE_` and skipping transient `/Memory/` cells) and flushes collision before teleporting. |

### Title-Side Override Guide (`UWcwSnapJumpHandler`) & Troubleshooting Notes

Subclass `UWcwSnapJumpHandler` (C++ or Blueprint) and set `Project Settings -> Extension -> Wcw Snap Jump -> CustomJumpHandlerClass`:

* **`OnGatherTitleCustomMeta` / `GatherStatAndGpuTelemetry`**: Append quest/event IDs, cutscene timestamps, custom `USTRUCT` JSON (`CustomJsonPayload` is automatically parsed into key-value rows in the HTML Catalog), or custom GPU profiler passes.
* **`ShouldTransitionLevel` / `HandleLevelTransition` / `RestoreStreamingLevels` / `HandlePostJumpSetup`**: Route map transitions through custom fade/async loaders and restore gameplay state after arrival.
* **`CanExecuteEditorViewportJump` (`v0.3.0+`)**: Return `false` (+ reason) if your Title stores logical stage IDs that cannot be opened as direct `.umap` assets in non-PIE Editor; the HTML Catalog and Editor Bridge automatically guide users to run PIE or copy `Wcw.SnapJump.JumpFile`.
* **`GatherIssueTrackerUiFields` / `FormatIssueTrackerSubject` / `GatherIssueTrackerCustomFields` (`v0.2.0+`)**: Customize Redmine UI controls, subject prefixes, and dynamic custom field injection.
* **Sharing `WcwSnapJumpReport/` Folder Externally**: Move or zip the entire `WcwSnapJumpReport/` directory (`index.html` + `snapjump_catalog.js` + `thumbs/` together). Turn on `bBundleFullResPngsInReport` if external recipients also need original full-resolution PNGs bundled inside `images/`.
* **Sample Plugin (UE 5.8 `CitySample`)**: [`Samples/WcwSnapJumpCityTest_Plugin.zip`](Samples/WcwSnapJumpCityTest_Plugin.zip)

## 日本語

**[▲ Back to Top / English](#wcwsnapjump-beta--unreal-engine-visual-scene-snapshot-html-telemetry-catalog--instant-jump-plugin)**

![Standalone HTML Telemetry Catalog JA](Doc/images/HtmlReport_Catalog_JA.jpg)

> **Beta Release Notice（ベータ版 `v0.3.0` 更新ハイライト）**
>
> 本プラグインは現在 **`v0.3.0` ベータ版**（`WcwSnapJump.uplugin` にて `"IsBetaVersion": true` 指定）として公開されています。`v0.3.0` では **スタンドアロン HTML テレメトリ台帳出力（`Saved/WcwSnapJumpReport/index.html`）**（DataTable 構築時の自動同時出力および `Export HTML Report` 単体出力、GPU負荷ソート、GPU Top 10 パス横断フィルタ、行クリックでのインライン詳細展開、2地点の Before/After 比較、CSV出力、日英即時切替）と、ブラウザから起動中の Unreal Editor へワンクリック遷移する **`127.0.0.1` Instant-ACK Editor Jump Bridge**（PIE 実行中は `UWcwSnapJumpHandler` 経由で独自ステージローダごと遷移、非 PIE 時は実在 `.umap` 検証＋未保存マップ保護つき別マップ自動ロード＆カメラ遷移、非対応レベル名は `Cmd` コピーへ自動フォールバック）を追加し、Editorメニュー位置を **`Tools -> Wcw SnapJump Viewer`** へ統一しました（`v0.2.2` までの全機能も収録）。

`WcwSnapJump` は、プレイ中の軽量スクリーンショット（PNGファイル自体）に **座標・カレントレベル・撮影プラットフォーム＆GPU／ハードウェア環境情報・フレーム負荷（Stat / GPU Top 10 / メモリ）・タイトル固有のイベント進捗度やカットシーン再生情報** を直接バイナリ埋め込み（PNG `tEXt` チャンク）し、**Webブラウザ（`index.html`）・Editor・PIE・コンソール実機（パッケージビルド）での一覧比較・Redmineチケット自動添付起票・ワンクリックでのシーンジャンプ＆状態再現**を実現する Unreal Engine C++ / Blueprint プラグインです。

* **PDFマニュアル（日本語版）**: [`Doc/WcwSnapJump_Documentation.pdf`](Doc/WcwSnapJump_Documentation.pdf)
* **PDFマニュアル（英語版）**: [`Doc/WcwSnapJump_Documentation_EN.pdf`](Doc/WcwSnapJump_Documentation_EN.pdf)

### 役割別ナビゲーション（誰が UE を起動し、誰はブラウザだけで済むか）

| 担当ロール | 必要な環境 | 主な使い方 |
| ----- | ----- | ----- |
| **PM / リード / QA / レビュアー** | **Webブラウザのみ** *（UEのインストール・起動不要）* | 共有フォルダ／NASに出力された `WcwSnapJumpReport/index.html` をダブルクリック直開き（`file://`・Webサーバー不要）し、GPU負荷ランキング・GPU Top 10パス・`CustomTitleTags`・2地点の Before/After 差分を確認・CSV出力。 |
| **アーティスト / レベルデザイナー / エンジニア** | **Unreal Editor ＋ ブラウザ** | HTML台帳の **`Jump`** ボタン（または `Tools -> Wcw SnapJump Viewer`）を1クリックし、`127.0.0.1` 経由で起動中エディタのカメラ（別マップ `.umap` の自動ロード対応）やPIE中キャラを現地へ即ワープ。Redmine直接起票も可能。 |
| **QA / コンソール実機テスター** | **パッケージ実機 / DevKit / PIE** | `Wcw.SnapJump.Shot [Tag]` で軽量メタデータ入りPNGを撮影、または `Wcw.SnapJump.ToggleMenu` をゲームパッドで操作して PS5 / XSX / Switch / Switch 2 / PC 実機上で登録地点を巡回ジャンプ。 |

### デモンストレーション動画（YouTube・UE 5.8 `CitySample` 実機収録）

| デモパート | 確認できる主な動作内容 | YouTube リンク |
| ----- | ----- | ----- |
| **1. PIE 撮影＆連続ジャンプ** (`Shot & Jump` / 29秒) | PIE実行中の `Wcw.SnapJump.Shot` 撮影と、左半分オーバーレイメニューからの連続ロケーションジャンプ | [https://www.youtube.com/watch?v=\_9tkhtKsjqI](https://www.youtube.com/watch?v=_9tkhtKsjqI) |
| **2. Editor ビューア＆パッケージ構築** (`EditorCheck` / 32秒) | `Wcw SnapJump Viewer` での負荷比較、サムネイルクリックによるEditorカメラ即移動、`DT_WcwSnapJump` 自動生成 | [https://www.youtube.com/watch?v=7EHGRMnf3EI](https://www.youtube.com/watch?v=7EHGRMnf3EI) |
| **3. パッケージ実機 撮影＆ジャンプ** (`Packaged Build` / 36秒) | パッケージ版での新規スナップショット追加撮影、事前焼き込みDataTableとの統合一覧表示、コントローラー操作での即ジャンプ | [https://www.youtube.com/watch?v=lxPwkk5PGUg](https://www.youtube.com/watch?v=lxPwkk5PGUg) |
| **4. Redmine チケット直接起票** (`v0.2.0` / 46秒) | `Wcw SnapJump Viewer` からのトラッカー・担当者・親チケット選択、`.png`/`.json` 自動添付起票とブラウザ確認 | [https://www.youtube.com/watch?v=aGKkPdFA2VY](https://www.youtube.com/watch?v=aGKkPdFA2VY) |
| **5. スタンドアロン HTML 台帳 ＆ Editor ジャンプ** (`v0.3.0` 新機能 / 1分47秒) | `index.html` 出力、`日本語 \| EN` 即時切替、行クリック詳細展開、2地点 Before/After 比較モーダル、ブラウザから別マップ `Big_City_LVL` への自動ロード＆ワンクリックカメラジャンプ | [https://www.youtube.com/watch?v=GBZN3e\_Nimk](https://www.youtube.com/watch?v=GBZN3e_Nimk) |

### 主な特徴

* **PNG単体完結のメタデータ＆撮影環境埋め込み (`FWcwSnapJumpSerializer` / `FWcwEnvironmentSnapshot`)**
  * 元画面のアスペクト比を維持した軽量PNG（既定で長辺 `512px`、16:9時は `512x288`）の `IHDR` 直後に独自 `tEXt` チャンク（`WcwSnapJump`）を埋め込み、同名 `.json` サイドカーも対で出力できます。
* **スタンドアロン HTML テレメトリ台帳 ＆ `127.0.0.1` Editor ジャンプブリッジ (`v0.3.0` 新機能 / Editorモジュール完全分離)**
  * `Tools -> Wcw SnapJump Viewer` の **`Export HTML Report`** ボタン（または **`Build DataTable (For Package)`** 実行時の自動同時出力）から、サーバー不要・`file://` 直開き対応の HTML 台帳（`Saved/WcwSnapJumpReport/index.html` + `snapjump_catalog.js` + 差分生成 `thumbs/*.jpg`）を出力できます。
  * UE5 を開いていない環境でもブラウザだけで **GPU ms / Frame ms / DrawCalls / RAM・VRAM 順ソート**、**機種別・フレーム予算超過（16.67ms / 33.33ms）・GPU Top 10 パス名・`CustomTitleTags`・Redmine 起票状態での横断絞り込み**、**行クリックでのインライン詳細展開（`CustomJsonPayload` 自動キー展開付き）**、**任意の2地点ピン留めによる Before / After 差分比較**、CSV 書き出しが可能です。
  * 同一 PC で Unreal Editor が起動していれば `127.0.0.1:48741..48755`（JSONP Instant-ACK・コマンドレット時無効・パッケージROM非混入）へ自動接続し、**PIE 実行中はタイトル固有の `UWcwSnapJumpHandler` 経由で完全ジャンプ、非 PIE 時は実在 `.umap` 確認と未保存パッケージ保護（`SaveDirtyPackages`）を通した別マップ自動ロード＆カメラ／サブレベル遷移、独自ロード仕様の論理レベル名は `Wcw.SnapJump.JumpFile` コピーへの自動縮退**を行います。
* **Editor専用の負荷・環境比較＆ジャンプビューア (`Tools -> Wcw SnapJump Viewer`)**
  * `Tools -> Wcw SnapJump Viewer`（`WCW Tools` セクション）から **Platform / GPU**・FPS・GPU時間・GPUボトルネック1位・メモリ使用量を比較し、サムネイルクリックで **Editorカメラの即移動（非PIE時）** または **ランタイムジャンプ（PIE実行中）** を行えます。
* **Redmine チケット直接起票・自動添付 (`v0.2.0+` / Editorモジュール完全分離)**
  * `Wcw SnapJump Viewer` 右ペインの **`Redmine Ticket Post`** タブから、選択中の `.png` と `.json` を自動バイナリアップロード（`POST /uploads.json`）したうえで子チケット・通常チケットを直接起票できます。接続先URL等は `Config/DefaultEditor.ini` で共有し、個人の `ApiAccessKey`（2FA環境対応）は `Saved/Config/` にのみ保存して誤コミットを防ぎます。
* **コンソール実機・パッケージビルド完全対応のアセット自動構築＆パッド操作対応UI**
  * **`Build DataTable (For Package)`** 1ボタンでパッケージ組み込み用アセットを生成・Cook登録（＋HTML台帳を自動更新）し、Switch / Switch 2・PS5・Xbox・PC のコントローラー操作で巡回ジャンプできます。
* **タイトル側で自在にOverrideできる拡張設計 (`UWcwSnapJumpHandler`)**
  * プラグイン無改造で C++ / Blueprint から状態収集・ロード待ち・ジャンプ後復元・`CanExecuteEditorViewportJump` による非PIE遷移ガード・タイトル専用のRedmine操作UI追加（`GatherIssueTrackerUiFields`）まで一括カスタマイズ可能です。

### HTML 台帳・Editor 連携の使い方（`v0.3.0` — [デモ動画](https://www.youtube.com/watch?v=GBZN3e_Nimk)）

1. **`Tools -> Wcw SnapJump Viewer`** を開き、**`Export HTML Report`**（またはパッケージ用アセットも同時に作る場合は **`Build DataTable (For Package)`**）をクリックします。
2. `Saved/WcwSnapJumpReport/` に `index.html`・`snapjump_catalog.js`・`thumbs/`（軽量320px JPEG）が出力され、自動でブラウザが開きます。他メンバーへ共有する際は `WcwSnapJumpReport/` フォルダごとZIPやNASへ置くだけで閲覧できます（高解像度元PNGもフォルダ内に同梱したい場合は `Project Settings -> Extension -> Wcw Snap Jump (HTML)` の `bBundleFullResPngsInReport` をONにします）。
3. 行の任意の場所をクリックすると直下に詳細パネル（GPU Top 10・環境・座標・`CustomTitleTags`・自動分解された `CustomJsonPayload`）が展開され、左端チェックボックスを2つ選ぶと下部バーから **2地点の Before / After 比較モーダル**を開けます。

![Before After Pin Bar](Doc/images/HtmlReport_ComparePin.jpg)

![Before After Comparison Modal](Doc/images/HtmlReport_CompareDiff.jpg)

### Redmine 連携セットアップ手順（`v0.2.0+` — [デモ動画](https://www.youtube.com/watch?v=aGKkPdFA2VY)）

1. **Redmine側の確認**: Redmine管理画面の `管理 -> 設定 -> API` にて **「RESTによるWebサービスを有効にする」** にチェックが入っていることを確認します。
2. **プロジェクト共有設定（`Config/DefaultEditor.ini`）**: `Wcw SnapJump Viewer` 上部の **`Redmine Settings...`**（または `Project Settings -> Extension -> Wcw Snap Jump (Redmine Project)`）を開き、**`Paste Full Project URL (Auto-Split)`** にプロジェクトURL（例: `http://192.168.1.50:3000/projects/sandbox`）を貼り付けると、ポート込みの `RedmineBaseUrl` と `ProjectIdentifier` に自動分割されます。
3. **個人APIアクセスキーのローカル保存（`Saved/Config/`）**: Redmineの「個人設定（`/my/account`）」右欄の **APIアクセスキー** を `Wcw SnapJump Viewer` の **`Redmine Ticket Post`** タブに入力して **`Test & Save Local`** を押します。
4. **チケット投稿**: 一覧でスナップショットを選び、トラッカー・カテゴリ・担当者（**`Assign to Me`** 付き）・親チケット・題名・説明を入力して **`Post Ticket to Redmine`** を押すと、`.png` と `.json` が自動添付され、Viewer と HTML 台帳の両方に `#番号` リンクバッジが表示されます。

### タイトル側でのOverride（C++ / Blueprint カスタマイズ例）

```cpp
// MyTitleSnapJumpHandler.cpp（非PIEジャンプ可否ガード ＋ Redmine操作UI追加例）
bool UMyTitleSnapJumpHandler::CanExecuteEditorViewportJump_Implementation(
	const FWcwSnapJumpData& SnapData, FString& OutRejectReason)
{
	// 独自ステージ管理で実在 .umap に直接飛べない論理レベル名の場合は false を返し、PIE実行またはCmdコピーへ安全に誘導
	if (SnapData.LevelPackageName.StartsWith(TEXT("StageID_")))
	{
		OutRejectReason = TEXT("Title logical stage ID requires active PIE session.");
		return false;
	}
	return true;
}

void UMyTitleSnapJumpHandler::GatherIssueTrackerUiFields_Implementation(
	const FWcwSnapJumpData& SnapData, TArray<FWcwIssueTrackerUiField>& OutUiFields)
{
	// 1. 優先度 (priority_id) ドロップダウン（Redmineの /enumerations/issue_priorities.json から候補と既定値を自動取得）
	FWcwIssueTrackerUiField PriorityUi;
	PriorityUi.FieldKey = TEXT("priority_id");
	PriorityUi.DisplayLabel = TEXT("Priority");
	PriorityUi.ControlType = EWcwIssueTrackerUiControlType::Dropdown;
	PriorityUi.TargetType = EWcwIssueTrackerFieldTarget::RedminePriority;
	OutUiFields.Add(PriorityUi);

	// 2. テキスト型 CustomField 入力欄
	FWcwIssueTrackerUiField TextCf;
	TextCf.FieldKey = TEXT("CustomFieldTest");
	TextCf.DisplayLabel = TEXT("CustomFieldTest");
	TextCf.ControlType = EWcwIssueTrackerUiControlType::TextBox;
	TextCf.TargetType = EWcwIssueTrackerFieldTarget::CustomField;
	TextCf.DefaultValue = TEXT("CustomWrite");
	OutUiFields.Add(TextCf);
}
```

#### 仕様上の留意点・トラブルシューティング

* **HTML台帳フォルダの移動・共有**: `index.html` 単体ではなく、`WcwSnapJumpReport/` フォルダ一式（`index.html` + `snapjump_catalog.js` + `thumbs/`）をセットで移動・共有してください。
* **非PIE時のジャンプ成立条件**: 独自ローダー等で `.umap` パッケージパス以外の論理ステージ名を記録している場合、非PIEエディタ上での無理なマップ遷移は行わず、`PIE Jump` 表示および `Wcw.SnapJump.JumpFile` コピーへ安全にフォールバックします。
* **チュートリアル／サンプルプラグイン（UE 5.8 `CitySample` 向け）**: [`Samples/WcwSnapJumpCityTest_Plugin.zip`](Samples/WcwSnapJumpCityTest_Plugin.zip)

## Development Note / 開発について

`WcwSnapJump` was developed with the assistance of generative AI, and reviewed/tested manually by the developer. Feel free to open an issue if you find any bugs or have suggestions!

本プラグイン（`WcwSnapJump`）の実装には生成AIを活用しています。コードの動作確認および調整は開発者が行っていますが、不具合や改善点があればIssue等でお知らせください。

## License / ライセンス

Released under the [MIT License](LICENSE). Copyright (c) 2026 [WinterCrownWORKS](https://winter-crown-works.com).