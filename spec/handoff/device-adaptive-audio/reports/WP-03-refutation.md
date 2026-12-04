# WP-03: 反証の結果の原文

対象のコミット: b8d8025（基準 979a121。03 の分は ab1a7b1・b6804cb・540e993・c64daae・0fc656f・24418cd）。観点ごとに 1 人が差分を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。2026-12-04 07:46 UTC に始め、08:32 UTC ごろ終わった。3 つの観点とも返り、落ちたものと確かめられなかった指摘は 0。指摘 9 件。反証で退けられたものは無い（6 件は一部だけ認められ、1 件は重さ「なし」に下げられた）。

整理したものと統括の判断は `../STATUS.md` 5 節「03（WASAPI・macOS・iOS）の反証の結果」にある。再現に使った小さなプログラム（偽の COM と偽の HAL で、実物のグルーをコンパイルしたもの）は作業用の場所（`/home/user/sonus-refute/scratch/wp03/`）にあって、ブランチには入れていない。Apple の SDK の値は、どれも記憶から書いたもので、確かめていない。

## 観点: windows（WASAPI のグルー: COM の約束、機器・描画・通知のスレッド、公開の順番）

### 確かめて問題が無かったこと

Each item says how I checked it.

1. COM correctness (run in the harness)
- My harness compiles the unmodified glue with fake COM objects under ASan and UBSan. A double release aborts. It counts every CoTaskMem allocation and free, and compares PropVariantInit with PropVariantClear.
- The acquire → release table holds on every exit:
  - Full read, 13 calls: OpenPropertyStore, GetValue ×5, IMMDevice::Activate(IDeviceTopology), GetConnector(0), GetConnectedTo, QI(IPart), IPart::Activate(IKsJackDescription), GetJackCount, GetJackDescription(0).
  - Enumerator absent, 14 calls: adds GetDeviceIdConnectedTo.
  - Property-only re-read, 6 calls.
- 86 fault-injection runs (E_FAIL, and S_OK with a null out at every call index, both topology modes, enumerator present and absent): no leak, no double release, PropVariantInit == PropVariantClear, every CoTaskMem string freed. That includes a non-conforming GetValue that fails but still fills the value. Every field is either correct or absent.
- vt checks: wrong vt for every key gives an absent field. I tried VT_EMPTY, BSTR, BLOB, I4, failure, and failure-but-filled.
- No BLOB is read: KSJACK comes from the IKsJackDescription struct. String copies use fixed buffers (text[256], name[sizeof raw->name], path[256]) through the existing WideToUtf8 with sizeof(buffer) (wasapi_endpoint_info.cpp:82, 93, 105, 127-128). That part is from reading.
- GetDeviceIdConnectedTo:
  - failure or an empty string gives bus Unknown;
  - "{2}.\\?\hdaudio#…" gives HdAudio;
  - usb# gives Usb;
  - bthenum and bthhfenum give Bluetooth.
- A re-read is deterministic (SameDeviceInfo is true).
- EndpointIdHash frees the id on every path and returns 0 on failure.

2. IIDs and keys (checked against the MinGW headers)
- Checked byte for byte: mmdeviceapi.h:124/127/134, functiondiscoverykeys_devpkey.h:11, devpkey.h:42 (EnumeratorName pid 24).
- devicetopology.h __CRT_UUID_DECL for IDeviceTopology :3006, IConnector :2620, IPart :2422 and IKsJackDescription :2039. The comments cite 2972/2589/2372/2025, which is only line drift.

3. Notification thread (run in the harness)
- OnPropertyValueChanged is filtered for pids 0..39 × both fmtids. It forwards exactly AudioEndpoint pids 0/3/8 and Device pid 14, and only for our id.
- It forwards nothing for another id, a null id, or before the hash is set.
- It uses only atomics: an FNV-1a-64 hash bounded to 512 units, an acquire load, and a release store. Two notifications give one pending flag.

4. Pending-flag state machine and rate limit (from reading)
- A notification during a read re-sets the atomic and signals, so it is not lost.
- A rate-limited change with a running stream is retried after the next refill. With the stream stopped, it is retried through EndpointRefreshWaitMs, and through WAIT_TIMEOUT && !streamRunning_.
- When the device is lost, the flag stays pending, the wait is INFINITE (no busy loop), and Reopen clears it. There is at most one spurious read, because the atomic is not cleared.
- streamRunning_, lastRefreshNs_, endpointRaw_ and propertyPending_ are used only on the device thread. The info is under infoLock_ and the stat is atomic.

5. Publish order (from reading)
- Every OpenStream failure exit comes before the publish. That covers :256, :257-260, :279-282, :300 (CheckedMul) and :305-308. The publish is at :315-317.
- The Reopen failure and HandleError post LOST without a publish, so LOST keeps the last info.
- CHANGED in Reopen and in MaybeRefreshEndpoint always follows the publish.
- The hash is set before the first read.
- A CHANGED with an unchanged format is harmless in DriverCore: there is no channel change and nothing is dropped.

6. Stat (R-2) and render-thread budget (from reading)
- infoRefreshMaxNs counts exactly the audio-branch reads on a running stream; streamRunning_ cannot change during a read. The OpenStream read is never on a running stream.
- dt excludes listener time.
- MaybeRefreshEndpoint runs outside SND_RT_SCOPE.
- MonotonicNanoseconds is steady_clock.
- The stat's reader is WP-05 per FINAL.md:410, so having no consumer yet is planned.

7. Pure-function calls
Every pure-function call in the glue matches the argument order and units the tests use (ns in, ms out). That covers DecideEndpointRefresh, EndpointRefreshWaitMs, NextInfoRefreshMaxNs, PropertyKeyConcernsEndpointInfo, PropertyChangeIsForEndpoint, ChooseBus, ResetPropertyStoreFields and KsJackEnumToByte.

8. Builds (run)
- My own MinGW gcc 13 builds used -DSND_WERROR=ON with -Wconversion -Wsign-conversion, for sonus_platform and sonus, at head b8d8025 and base 979a121. Each has the same 4 errors, all pre-existing and all outside WP-03's new code:
  - wasapi_notification_client.hpp -Werror=non-virtual-dtor, in 2 TUs (base line 15, head line 26);
  - base/include/snd/base/pool.hpp:208 sign-conversion;
  - livelink/src/socket.cpp:45 sign-conversion.
- So `sonus` did not finish linking in either build, for reasons outside WP-03.
- wasapi_endpoint_info.cpp, device_kind.cpp and device_name.cpp compile clean. Extra flags (-Wuseless-cast, -Wold-style-cast, -Wdouble-promotion, -Wnull-dereference, -Wformat=2, -Wvla) add nothing in the WASAPI TUs.
- clang 18 for the x86_64-w64-windows-gnu target, with a wide warning set including -Wshorten-64-to-32, -Wcomma and -Wshadow-all, reports nothing in the WASAPI files.
- The only new clang warning is -Wold-style-cast at contract/public/include/snd/types.h:528. That is a C header from commit 6ff5b76 (the contract), not a WP-03 file, and the flag is not a house flag.

9. Tests
The platform ctest passes: 25 tests, with platform_device_play_test skipped.

### 確かめていないこと

Not run:
- Anything on real Windows.
- MSVC or clang-cl builds.
- The R-3 frequency of store failures on hardware.

Not checked against the Windows SDK:
- The SDK names the method IPart::GetTopologyObject, where MinGW has GetTopologyObjects. This is decision 2, and the glue avoids it by using IConnector::GetDeviceIdConnectedTo.
- The exact string format of GetDeviceIdConnectedTo ("{2}.\\?\…", from knowledge).
- That PropVariantInit is a macro in the SDK.
- That KSJACK_DESCRIPTION has the same layout as in MinGW.

OS behaviour assumed, not checked:
- The OS updates the property store before it sends OnPropertyValueChanged.
- A rename is notified on Device FriendlyName pid 14 and not only on DeviceDesc (pid 2).
- The endpoint store's EnumeratorName (pid 24) returns the parent bus (USB, BTHENUM, HDAUDIO) and not something like "SWD". If it returned "SWD", the bus would be Other and the topology fallback would be skipped; the brief chose to use the topology only when the enumerator is absent.
- How Bluetooth LE devices show up in GetDeviceIdConnectedTo.

Observations, not findings:
- Each property re-read also re-reads the enumerator on the render thread, although it cannot change. That is 1 of the 5 GetValue calls, a small cost.
- The friendly-name buffer is copied with an uninitialised tail after the NUL. Every reader stops at the NUL, and the harness showed the result is deterministic.

0 findings dropped.

Scratch cleanup: the base worktree I added under the scratch directory has been removed with git worktree remove. The review worktree is unchanged (clean, at b8d8025).

No new memory items.

### 指摘 windows-1: A failed property-only re-read publishes a different, non-UNKNOWN kind plus CHANGED for USB and Bluetooth endpoints, and it stays wrong

- 重さ（指摘した側）: major
- 場所: `platform/src/windows/wasapi_output_device.cpp`:445
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** MaybeRefreshEndpoint calls ReadEndpointRaw(device_, false, &endpointRaw_). That resets only the property-store fields, which are formFactor, physicalSpeakers, jack and name (ResetPropertyStoreFields, wasapi_endpoint_logic.hpp:135). Decision 4 keeps bus (ChooseBus, wasapi_endpoint_logic.hpp:143; wasapi_endpoint_info.cpp:160), and the KSJACK facts are kept too.

When OpenPropertyStore or GetValue(FormFactor) fails during the re-read, the form factor becomes absent but the kept bus is still there. WP-02's table then derives a kind from the bus alone (device_kind.cpp:253 gives EXTERNAL_DAC for a USB bus; device_kind.cpp:271 gives BLUETOOTH when the form is not given). It does not give UNKNOWN:
- USB Headset (5) becomes EXTERNAL_DAC (13).
- Bluetooth Headphones (10) and Bluetooth Headset (11) become BLUETOOTH (9).
- HDA laptop speakers become SPEAKERS (3) with transport UNKNOWN when only FormFactor fails, and UNKNOWN (0) when the store fails.

PublishDeviceInfo then returns true and CHANGED is posted (wasapi_output_device.cpp:446-457). DecideEndpointRefresh has already cleared propertyPending_ (:442), so nothing retries. The wrong kind stays until the next property notification, and a later LOST carries it.

This breaks the brief's stated outcome: WP-03-platform-os-glue.md:13 says "the raw field stays absent and WP-02's tables produce UNKNOWN". It also breaks D-221 (never guess): a USB headset is reported as an external DAC. The R-3 decision rests on the premise that the result is UNKNOWN, and that premise is false for every non-HDAUDIO bus. See STATUS.md:414 and reports/WP-03.md:272 and :402. The independent test WindowsFailedReadsNeverBecomeAGuessedKind (platform/test/indep_os_glue_logic_test.cpp:639-668) claims "kept topology / bus do not make up a kind", but it only uses an HDAUDIO endpoint, so it cannot see this.

The output profile changes with the kind; for example, BLUETOOTH_HEADPHONES becomes plain BLUETOOTH. The trigger is rare: a transient store or read failure on a re-read. Its frequency on real hardware is unknown.

**Evidence.** Run with my harness. It compiles the unmodified wasapi_endpoint_info.cpp, wasapi_notification_client.cpp, device_kind.cpp and device_name.cpp from b8d8025 against shim Windows headers with fake COM objects, under ASan and UBSan. Section 9 of the harness: an open with a full read, then a property-only re-read whose store or FormFactor read fails, then MapWindowsEndpoint and SameDeviceInfo. Output:
  USB headset (enumerator USB, ff Headset)      open: kind  5 transport  3 | OpenPropertyStore fails: kind 13 transport  3  -> PublishDeviceInfo true, CHANGED
  USB headset (enumerator USB, ff Headset)      open: kind  5 transport  3 | GetValue(FormFactor) fails: kind 13 transport  3  -> CHANGED
  USB headset (no enumerator, topology usb#)    open: kind  5 transport  3 | OpenPropertyStore fails: kind 13 transport  3  -> CHANGED (same for GetValue(FormFactor))
  BT A2DP headphones (BTHENUM, ff Headphones)   open: kind 10 transport  4 | OpenPropertyStore fails: kind  9 transport  4  -> CHANGED (same for GetValue(FormFactor))
  BT hands-free (BTHHFENUM, ff Headset)         open: kind 11 transport  4 | fails: kind  9 transport  4  -> CHANGED (both modes)
  HDA laptop speakers (HDAUDIO, ff Speakers)    open: kind  1 transport  1 | OpenPropertyStore fails: kind 0 transport 0 ; GetValue(FormFactor) fails: kind 3 transport 0 -> CHANGED
  PASS: 0 check failures

The code path, from reading:
- wasapi_endpoint_info.cpp:150-161: ReadEndpointRaw(withTopology=false) calls ResetPropertyStoreFields. ReadProperties returns false without touching the bus when OpenPropertyStore fails. ChooseBus(false, ..., previous) keeps the previous bus.
- wasapi_output_device.cpp:442 sets propertyPending_ = step.pendingAfter, which is false after a read. :445-446 read, then publish. CHANGED follows when the info changed.

**Reproduction.** Build:
cd /home/user/sonus-refute/scratch/wp03/review-windows/harness
g++ -std=c++20 -g -O1 -fsanitize=address,undefined -include prelude.h -isystem shim -I/home/user/sonus-refute/wt/wp03/platform/include -I/home/user/sonus-refute/wt/wp03/platform/src -I/home/user/sonus-refute/wt/wp03/contract/internal/include -I/home/user/sonus-refute/wt/wp03/contract/public/include -I/home/user/sonus-refute/wt/wp03/base/include
Compile harness.cpp and the two glue TUs this way and link them with dk.o and dn.o (device_kind.cpp and device_name.cpp from the worktree). A prebuilt binary is ./harness.

Run:
./harness | grep 'open: kind'

Harness source: /home/user/sonus-refute/scratch/wp03/review-windows/harness/harness.cpp (section 9, from line 597).

**Suggested fix.** Tell "the read failed" apart from "the property is absent" on a re-read.

The smallest fix: ReadEndpointRaw, or a re-read variant of it, reports whether OpenPropertyStore succeeded and which GetValue calls failed. As opposed to returning VT_EMPTY, which means the property is absent.
- In MaybeRefreshEndpoint, a failed store open or a failed FormFactor read publishes nothing and leaves endpointRaw_ unchanged.
- In that case it keeps propertyPending_ set, so DecideEndpointRefresh retries after 250 ms. This needs a pure helper and a unit test.
- A failed GetValue of another field keeps that field's previous value.

If the brief's "failure = absent" rule must stand as written, the alternative is to also reset bus and the KSJACK facts on a failed re-read, so the result really is UNKNOWN as STATUS.md R-3 assumes.

Either way:
- Add USB and Bluetooth cases to WindowsFailedReadsNeverBecomeAGuessedKind (indep_os_glue_logic_test.cpp:639).
- Correct STATUS.md:414 and reports/WP-03.md:272 and :402, which state UNKNOWN.

**Verifier (corrected claim).** Narrower claim that holds: on a property-only re-read (wasapi_output_device.cpp:445) the glue keeps the bus and the KSJACK facts (wasapi_endpoint_logic.hpp:131-145, wasapi_endpoint_info.cpp:150-161). So when OpenPropertyStore fails, an endpoint whose kept bus is USB, Bluetooth or Bluetooth LE does not become UNKNOWN. It becomes the connection-class kind with its transport kept: EXTERNAL_DAC/USB, or BLUETOOTH/BT or BT-LE. A CHANGED is posted, and the value stays until the next property notification or re-open, because propertyPending_ was cleared at :442. When only GetValue(FormFactor) fails, the result depends on JackSubType: without one the result is the same; with KSNODETYPE_HEADSET or SPEAKER on USB the kind does not change and no CHANGED is posted. Bluetooth always drops to BLUETOOTH, because WinRow checks the bus first. The text in STATUS.md:414 and reports/WP-03.md:272/:402, and the summary line of the brief at :13, say "UNKNOWN". That is wrong for these buses. The only test, indep_os_glue_logic_test.cpp:647-652, covers only HDAUDIO.

Parts that are refuted:
(a) "breaks D-221 / a guess". D-221, types.h:413 and :417-419, and device_info.hpp:8-10 define BLUETOOTH ("form unknown") and EXTERNAL_DAC ("what is plugged into it is NOT reported") as connection classes. device_kind.cpp:370 says a USB headset is EXTERNAL_DAC whenever its form is not reported. The published value is therefore the contract's "form not known" value, built from facts that cannot change without a re-open. No form is inferred.
(b) "every non-HDAUDIO bus". Buses Other (e.g. SWD) and Unknown do give UNKNOWN.
(c) "the code is wrong against the brief". The brief's detailed design prescribes this behaviour: failure leaves the field absent (:42), the topology and bus fallback is used at open (:44-48), the topology facts of the last open are kept (:95), and pending is cleared before the read (:93). Line 13 is a loose summary of that design. The same design already gives EXTERNAL_DAC at open for a USB endpoint whose store fails and whose topology id names usb#.

The substance of R-3 holds: a failed read drops to the least specific value the kept facts allow, with a CHANGED until the next notification, and no form is guessed. Only its wording "UNKNOWN" is inexact.

**Verifier (evidence).** Reproduced: I ran /home/user/sonus-refute/scratch/wp03/review-windows/harness/harness. The output matched the reviewer's: USB 5->13 t3; BT 10->9 and 11->9 t4; HDA 1->0 when the store fails and 1->3 t0 when only the form factor fails. PASS.

Independent re-derivation: /home/user/sonus-refute/scratch/wp03/verify-windows/reread.cpp. It uses the real ResetPropertyStoreFields, ChooseBus, JackFromGuidString, BusFromEnumerator, MapWindowsEndpoint and SameDeviceInfo from libsonus_platform.a and models wasapi_endpoint_info.cpp:87-110 and :150-162 statement by statement. Built with g++ -std=c++20 -fsanitize=address,undefined. Output (k = kind, t = transport):
- USB headset, enum USB, no JackSubType: re-read with store failing k13 t3 CHANGED; re-read with ff failing k13 t3 CHANGED.
- USB headset, JackSubType HEADSET: store failing k13 CHANGED; ff failing k5 t3, same (no CHANGED).
- USB headset, no enumerator, topology usb#: at open with the store failing, already k13 t3, which is the brief's fallback design.
- USB speakers, jack SPEAKER: store failing k13; ff failing k3, same.
- BT A2DP: k10 -> k9 t4. BT HFP: k11 -> k9 t4. BT LE: k10 -> k9 t5.
- HDA laptop speakers: store failing k0 t0; ff failing k3 t0.
- Enumerator SWD with ff Speakers: k0 t0 in both cases. So it is not every non-HDAUDIO bus.
- The reviewer's alternative fix (also reset the bus and KSJACK facts) gives k0 t0 everywhere, which drops the true transport (t3/t4/t5).

Code read: wasapi_output_device.cpp:442 (pending cleared), :445 (read), :446 and :454-457 (publish, then CHANGED). wasapi_endpoint_logic.hpp:135-145. wasapi_endpoint_info.cpp:89 and :160. device_kind.cpp:253, :271 and :279 (Bluetooth is checked before the form factor), plus :370. types.h:413 and :417-419. device_info.hpp:8-10. CONTRACTS.md D-221 (:610). Brief WP-03:13, :42, :44-48, :93 and :95.

ctest -R '^platform' passes, and the indep test WindowsFailedReadsNeverBecomeAGuessedKind passes; as the reviewer said, it covers only HDAUDIO. Not run: anything on Windows; whether real USB endpoints expose JackSubType (from knowledge, not checked); how often a store or GetValue read fails on real hardware.

**Verifier (fixAdvice).** No code change is needed for correctness.

1. Correct the wording in STATUS.md:414, reports/WP-03.md:272 (hardware checklist) and reports/WP-03.md:402. New text: "a failed re-read drops the kind to the least specific value the kept facts allow: UNKNOWN, or BLUETOOTH / EXTERNAL_DAC (form not reported) with the transport kept when the kept bus is Bluetooth / USB; CHANGED until the next notification or re-open." Optionally add a note under brief :13 that it summarises :42 and :95.

2. Add USB and Bluetooth cases to the test of the re-read reset, in indep_os_glue_logic_test.cpp:639 or in os_glue_logic_test.cpp. Take Win(5,...,"USB"), Win(3,...,"BTHENUM") and a BTHLE endpoint, apply ResetPropertyStoreFields, and assert EXTERNAL_DAC/USB, BLUETOOTH/BT and BLUETOOTH/BT_LE. These are form-free kinds with the transport kept, never a form-bearing kind such as HEADSET or BLUETOOTH_HEADPHONES.

Do NOT take the reviewer's alternative fix of resetting the bus and KSJACK facts on a failed re-read. It contradicts brief :95 and discards true transport facts without making anything more correct.

The other option, telling a failed read apart from an absent property, keeping the previous fields and retrying, would avoid the flap. It changes the brief's explicit rules at :42 and :93, though. It is an optional follow-up for the orchestrator to weigh with the R-3 hardware check, not a defect fix.

## 観点: apple（macOS の Core Audio と iOS の AVAudioSession のグルー: 性質、スコープ、スレッド、経路の変化）

### 確かめて問題が無かったこと

All harnesses and binaries are under /home/user/sonus-refute/scratch/wp03/review-apple/. Each item below says how it was checked.

(1) Compile and tests. RAN ctest '^platform' in the existing build: 25/25 passed, device_play skipped. RAN g++ and clang++ -fsyntax-only with -Werror -Wconversion -Wsign-conversion -Wshorten-64-to-32 against hand-written mock SDK headers (mocksdk/, values from knowledge) on:
- macos_devices.cpp, macos_device_watch.cpp and coreaudio_output_device.cpp (macOS)
- coreaudio_output_device.cpp (TARGET_OS_IPHONE=1)
- ios_audio_session.mm, as clang ObjC++ -fobjc-arc -Wall -Wextra -Werror
None gave a diagnostic. Checked by reading: noexcept and default arguments match between declaration and definition (RefreshRoute(bool = true) at hpp:102, ApplyChannelsAndAnnounce(ch, bool = true) at hpp:105), all call sites, whole-file __APPLE__ guards, and names used across the TARGET_OS_IPHONE branches.

(2) Core Audio. RAN mac_run M1-M3:
- Every CFString is released (live count 0 at exit) and every GetValue size is checked.
- Layouts: stereo descriptions 0x3; 5.1 descriptions and bitmap 0x3f; Stereo tag expands to 0x3 and Mono to 0x4.
- 17/25/26 descriptions, a claimed count larger than the data, bitmap bit 21 and an 8-byte layout all give mask 0 with no out-of-bounds read.
- Names longer than 127 bytes are truncated and flagged 0x2. The 1024-byte case gives an empty name; that comes from the existing CopyCfString limit.
- Transport is read with global scope; DataSource and PreferredChannelLayout with output scope and kElementMain = 0. The selectors, scopes, FourCCs and the static_assert bit positions are from knowledge, not checked against an SDK.

(3) macOS listeners and ProcessEvents. RAN mac_combos, which enumerates kMacDefaultChanged / kMacDeviceFormat / kMacDeviceEndpoint × followDefault × lost:
- No publish without a CHANGED anywhere. Every CHANGED follows its publish (gen increments before the event).
- Decision 7 works: chosen device with D+E coalesced gives CHANGED HEADPHONES (M9).
- Default to HDMI and an HDMI layout change each give one CHANGED (M7).
- A failed switch gives LOST and the watch is not retargeted (M8).
- A reopen by UID publishes the new layout (M6).
- Listeners: 0 left and 0 remove errors after every destroy. The add and remove loops are symmetric over kDeviceProps.
- control_ is held at every RefreshRoute and PostEvent.
- The only bad rows are the CHANGED-while-lost rows in finding 1.

(4) iOS. RAN ios_run vs ios_run_base (979a121) over reason 0..8 × media-lost × channel change × port change, using the real coreaudio_output_device.cpp with a C++ stand-in for IosAudioSession. The only differences from base are the intended ones:
- Reasons 0/3/5/6 with a port change and the same format now give CHANGED with gen +1 (brief §2).
- Reason 7 with a channel change now gives LOST with no reconfigure instead of CHANGED (R-1). Every reason-7 row is LOST with gen kept.
- No publish in any media-lost row.
stream_policy_test.cpp:163-172 is unchanged and passes. Checked by reading: FillRoute stores the real portCount, fills at most 4 ports and 16 labels, and copies the name inside Query()'s @autoreleasepool. The UTF8String lifetime is fine under ARC inner-pointer semantics. Port types map to the WP-02 enum.

(5) Media services. RAN: lost, then reset, gives LOST(gen 1) then CHANGED(gen 2); BuildUnit publishes before the CHANGED, and LOST is not repeated when already lost.

(6) Buffers. 512-byte aligned layout buffers have size checks before and after every GetPropertyData. LayoutLabelCount caps descriptions to what the size holds. Every IosRouteRaw and MacEndpointRaw index is bounded by kMaxLayoutLabels or the 4-port limit.

Praesidium units: the .cpp files are ['macos'] / ['macos','ios'] and there is no .mm unit, as the brief says. No device name reaches a log.

### 確かめていないこと

Nothing Apple was built or run with a real macOS or iOS SDK or on hardware. The mock SDK headers and the fake HAL / AudioUnit / AVAudioSession stand-ins are from knowledge, so every selector, scope, FourCC, label, bit position and availability is 'from knowledge, not checked'. The .mm was syntax-checked only as Linux-target ObjC++ against mock Foundation/AVFoundation. The attempt with an apple-ios triple failed on glibc headers and was abandoned.

Not checked:
- Whether the HAL actually notifies DataSource and PreferredChannelLayout listeners, or sends format notifications for a dead device.
- AUHAL DefaultOutput lag: kAudioOutputUnitProperty_CurrentDevice may still name the old device when kMacDefaultChanged is processed.
- Whether Apple-silicon built-in devices expose a data source.
- The real values of the iOS channelLabel and the actual thread and reason sequences of route-change notifications.

Not in my lens: the Windows files and the logic-only headers outside endpoint_logic.hpp.

Dropped (2):
(a) The `@available(iOS 17.0, *)` guard on the six newer AVAudioSessionPort constants (ios_audio_session.mm:64). From knowledge, not checked, they exist since iOS 14, so iOS 14-16 report UNKNOWN for DisplayPort, Thunderbolt and similar ports. The brief prescribes the guard (WP-03 brief :155) and the result is UNKNOWN, never a wrong kind, so I did not report it.
(b) An existing race in MacDeviceWatch: Close() calls watch_.Stop() at :349 without control_, while RefreshRoute can call watch_.Retarget on the dispatch queue. device_ and the listener set are not synchronised between the two, so listeners could stay registered on a freed watch. WP-03 did not introduce it.

Memory: no memory notes were used and none are worth saving from this review.

### 指摘 apple-1: macOS format branch posts CHANGED while lost, and since WP-03 that CHANGED announces stale info of a device that is not playing

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.cpp`:494
- 反証の側の判定: confirmed、重さ minor

**Claim.** This is the only one of the three flagged combinations that occurs. When lost_ is true and a kMacDeviceFormat bit arrives without kMacDefaultChanged, the format branch calls RefreshRoute(!lost_). That deliberately skips the publish, but the branch still posts CHANGED when the latency, period or rate moved, so the CHANGED announces info that was not published. The endpoint branch two lines below avoids this on purpose: line 506 says 'Not while the chosen device is lost: a CHANGED would announce a device that does not play'. The format branch has no such guard. compose turns every CHANGED into lostNow = 0 (api/compose/compose.cpp:239-242), so the app sees 'not lost' while the unit is uninitialised. In the follow-default case the CHANGED also carries the old device's kind and mask (BUILTIN) while the real default is HDMI. Before WP-03 the CHANGED carried no info, so the stale kind is new; the CHANGED itself is older (it is in 979a121). The iOS route branch does the same while media services are lost: reasons 1/2/4/8 and the channel switch still post CHANGED with gen unchanged. That is the same as at base, and the orchestrator accepted it only for the channel switch.

**Evidence.** Ran /home/user/sonus-refute/scratch/wp03/review-apple/mac_combos. It drives the real coreaudio_output_device.cpp, macos_devices.cpp and macos_device_watch.cpp against a fake HAL whose SDK values are from knowledge. The run enumerates D/F/E × followDefault × lost. Output:
' 0 1 0 1 0 | CH(g1 k1 m3) | gen 1->1  CHANGED-WHILE-LOST'
' 1 1 0 1 0 | CH(g1 k1 m3) | gen 1->1  CHANGED-WITH-STALE-INFO(truth k7 m3)  CHANGED-WHILE-LOST'
' 1 1 0 1 1 | CH(g1 k1 m3) | gen 1->1  CHANGED-WITH-STALE-INFO(truth k7 m3f)  CHANGED-WHILE-LOST'
mac_combos_base (979a121 sources) shows the same rows as CH(g0 k0 m0), i.e. a CHANGED with no info. mac_run M4: 'format bit while lost: events=[ CHANGED(gen 1 kind 13 ...) ]' and 'endpoint bit while lost: events=[ ]'. M5 (died + format coalesced in one pass): 'events=[ LOST(...) CHANGED(...) ]', so a LOST is followed straight away by a CHANGED that cancels it in compose. No combination publishes without a CHANGED. ios_run vs ios_run_base: rows '1 1 0 0 | CHANGED(gen 1, ch 2) | 1->1' (media lost, reason 1) exist in both.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp03/review-apple && ./mac_combos | grep LOST; ./mac_combos_base | grep LOST; ./mac_run | sed -n '/^M4/,/^M6/p'

**Suggested fix.** Guard the format CHANGED the way the endpoint branch is guarded: `if (!lost_ && (refreshed || PeriodFrames() != oldPeriod || SampleRate() != oldRate)) PostEvent(Changed...)`. Keep RefreshRoute(false) for period and latency bookkeeping. Recovery from lost already posts its own CHANGED from the reopen path at :485-489 after BuildUnit publishes. On iOS, apply the same rule to the Refresh path at :447-455 while mediaLost (lost_). If the channel-switch CHANGED while media-lost stays accepted, document it next to the code.

**Verifier (corrected claim).** The finding holds. Two points need wording changes, and one point should be added.

What holds:
- On macOS, while `lost_` is set, a format bit that arrives without `kMacDefaultChanged` takes the format branch (coreaudio_output_device.cpp:494-502). That branch calls `RefreshRoute(false)`, so nothing is published, but it still posts CHANGED whenever latency, period or rate moved.
- The endpoint branch refuses to do this while lost (:506-508), and gives the reason in its comment.
- compose clears `lostNow` on every CHANGED (api/compose/compose.cpp:239-242). device_info.cpp:194 then drops SND_DEVICE_INFO_LOST, which types.h:482 defines as "the device is gone".
- So the app sees a device that is not lost and shows the last published facts of the old device. In the follow-default case those are the old default's facts while the real default is another device and the unit is uninitialised. In the chosen-device case the device is dead and the CHANGED reports period 4096 (the slice fallback).

Wording to fix:
1. The CHANGED event does not carry any info: `DeviceEvent` is {kind, channels, rate, period}. Readers see stale info through `CurrentDeviceInfo` (the last published value). Under LOST, stale info is allowed ("other values = last known"). The actual defect is the CHANGED that clears LOST; the stale kind is a consequence of it.
2. "Unit uninitialised" is only true in the follow-default case, after `Reconfigure` failed. In the chosen-device case the unit is still initialised, but its device is dead.

What to add on who introduced it:
- A CHANGED while lost on a period or rate change already happened at 979a121.
- WP-03 widened the trigger. It added `refreshed ||`, so a latency-only change while lost now also posts CHANGED, where 979a121 posted nothing.
- WP-03 also edited this exact branch to stop publishing while lost, yet kept the CHANGED. That contradicts its own decision 7.

iOS:
- While media services are lost, the route branch still posts CHANGED for reasons 1, 2, 4 and 8 and for the channel switch (:440-455 together with stream_policy.cpp:132-144). This is identical to 979a121 and is not a WP-03 regression.
- STATUS records the CHANGED for the channel switch as an accepted behaviour change.

**Verifier (evidence).** **Code read** (worktree b8d8025)
- platform/src/apple/coreaudio_output_device.cpp:494-502: the format branch is `RefreshRoute(!lost_)` followed by `if (refreshed || PeriodFrames()!=oldPeriod || SampleRate()!=oldRate) PostEvent(Changed)`. There is no `lost_` guard on the CHANGED.
- :506-508: the endpoint branch requires `!lost_`, and its comment says a CHANGED while lost would announce a device that does not play.
- The 979a121 version of the same branch is `RefreshRoute(); if (PeriodFrames()!=oldPeriod || SampleRate()!=oldRate) PostEvent(Changed)`. So the CHANGED is older than WP-03; WP-03 added `refreshed ||`, which includes a latency-only change.
- platform_output_device.cpp:27-33: the event is {kind, channels, rate, period} and carries no info.
- compose.cpp:239-242 sets `lostNow=0` on CHANGED. device_info.cpp:194 then clears SND_DEVICE_INFO_LOST. sonus.h:156 says "the device's SND_DEVICE_EVENT_CHANGED does [clear LOST]".
- I ran `build/api/test/api_output_device_test --filter LostOrderAndFlag`: OK. That test checks that CHANGED clears the LOST flag.

**Reviewer's harness, checked before trusting it**
- The DWARF names show that obj-mac/*.o were compiled from /home/user/sonus-refute/wt/wp03/platform/src/apple/*.cpp.
- `git show 979a121:...` piped to `diff -q` shows base_src/apple/* is identical to 979a121.
- The SDK values in mocksdk are from knowledge and not checked. The behaviour here depends only on symbolic selector-to-bit mapping, so this does not affect the result.
- I re-ran ./mac_combos and ./mac_combos_base and got exactly the rows quoted in the finding (for example ` 1 1 0 1 0 | CH(g1 k1 m3) | gen 1->1  CHANGED-WITH-STALE-INFO(truth k7 m3)  CHANGED-WHILE-LOST`; base gives `CH(g0 k0 m0) ... CHANGED-WHILE-LOST`).
- mac_run M4/M5 reproduce as quoted.
- ios_run and ios_run_base: rows with lost=1 and reason 1/2/4 give CHANGED in both.

**My own harness:** /home/user/sonus-refute/scratch/wp03/verify-apple/
- It uses a copied fake HAL with two additions: a per-device latency, and tracking of whether the unit is initialised.
- driver.cpp is built by build.sh / build_driver.sh against three source sets: the worktree, 979a121, and the worktree with `!lost_ &&` added to the format CHANGED.
- Run with `./driver_new; ./driver_base; ./driver_fix`.

| Scenario | driver_new | driver_base | driver_fix |
|---|---|---|---|
| **A**: chosen device dies, then a separate nominal-rate notification | `LOST` then `CHANGED ch 2 rate 48000 period 4096 \| info gen 1 kind 13 'USB DAC' \| unitInit 1 \| LOST flag -> 0` | same CHANGED (gen 0) | no CHANGED |
| **B**: died and format coalesced | `LOST` then `CHANGED` | same | `LOST` only |
| **C0**: follow-default; switch to a 6-ch HDMI fails (LOST); then a format bit, HDMI has the same buffer and rate but a different latency | `CHANGED ... info gen 1 'Speakers' \| unitInit 0 \| LOST flag -> 0` | no event | no event |
| **C1**: as C0, but HDMI buffer 1024 | CHANGED period 1024 | CHANGED period 1024 | no event |
| **D**: format change when not lost | CHANGED | CHANGED | CHANGED |
| **A, recovery** (same UID returns with a new id) | CHANGED | CHANGED | CHANGED |

C0 shows the CHANGED while lost that WP-03's `refreshed ||` added. Everything else in the C rows is older than WP-03.

**Not run**
- No real macOS or iOS. Whether the HAL actually sends NominalSampleRate or BufferFrameSize notifications on a removed device, or together with DeviceIsAlive, is from knowledge and not checked. Reachability is therefore rare: either a dead chosen device, or a failed SetClientFormat/Initialize on a default change.

**Aside, separate from this finding** (scenario E, verified for 979a121 and new)
- After the follow-default `Reconfigure` failure, the next default change to a device with the same channel count clears `lost_`. It then posts CHANGED and, since WP-03, also publishes the new device (gen 2, kind 13), while the unit stays uninitialised and is never started (`unitInit 0 unitStarted 0`).
- ApplyChannelsAndAnnounce:247-248 restarts nothing on that path. That is a 979a121 bug, and with WP-03 it now publishes for a unit that did not re-open, against S2.
- The fix proposed below does not change this.

**Process note:** my first build.sh ran 4 compiles in parallel, above the -j2 guideline; I changed it to sequential afterwards.

**Verifier (fixAdvice).** **The smallest correct fix** is at coreaudio_output_device.cpp:500:
`if (!lost_ && (refreshed || PeriodFrames() != oldPeriod || SampleRate() != oldRate)) PostEvent(Changed, ...)`

Keep `RefreshRoute(!lost_)`, so the period, latency and watch retargeting are still kept up to date. Ran with driver_fix (I wrote it; it is not in the worktree), cases A–D:
- No CHANGED is posted while lost.
- On recovery, the chosen device's rebuild (:485-489) still publishes and posts CHANGED.
- A normal format change still posts CHANGED.
- Follow-default recovery goes through the default-change branch (:459-470) and is not affected.

**How to test it:** following the R-1 pattern, move the decision into endpoint_logic.hpp, for example as `MacFormatEventPostsChanged(lost, refreshed, periodChanged, rateChanged)`. Test it in os_glue_logic_test.cpp; the Apple glue itself cannot be compiled here. Update the comment at :496-498, and record "979a121 posted CHANGED from the format branch while lost; now none" in the report's list of behaviour changes.

**iOS:** do not change it in WP-03 without the orchestrator. CHANGED for reasons 1/2/4/8 and for the channel switch while media services are lost is the same as at 979a121. The channel-switch case is already recorded in STATUS. If it is changed, do it in `PlanIosRouteChange` / `IosRouteChangeEvent`, with `mediaLost` yielding no event.

**Separately (out of this finding):** after a failed `Reconfigure` with follow-default, a default change to a device with the same channel count must re-initialise and restart the unit, and only then publish. The same-channel-count path of `ApplyChannelsAndAnnounce` must therefore not be treated as "re-opened" while `lost_`.

### 指摘 apple-2: An endpoint change between the endpoint read and watch_.Start (Open) or watch_.Retarget (reopen) is never reported

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.cpp`:300
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Open reads and publishes the endpoint in BuildUnit → RefreshRoute → MacQueryEndpoint (:290 → :211 → :167). It only installs the new data-source and preferred-layout listeners afterwards, in watch_.Start at :300. If headphones are plugged in during that window (the data source changes from ispk to hdpn), no listener fires. The published kind stays BUILTIN_SPEAKER until that property changes again, for example when the headphones are unplugged. The reopen path at :485 (BuildUnit) then :487 (watch_.Retarget) has the same window. Format properties had this window before WP-03, but the endpoint properties and the published kind are new in WP-03. The WASAPI side of the same package re-reads after registering (report decision 1). The Apple side does not.

**Evidence.** Ran ./mac_run, scenario M10. g_afterNameRead flips the data source to 'hdpn' right after MacQueryEndpoint's last read, before watch_.Start:
'M10 headphones plugged while Open reads the device (after MacQueryEndpoint, before watch_.Start)
  default device:  after open + queue: events=[ ]  now gen 1 kind 1 ... name 'MacBook Speakers'
  (data source now 'hdpn' = headphones)
  chosen device:  after open + queue: events=[ ]  now gen 1 kind 1 ...'
I expected kind 4 (HEADPHONES) and a CHANGED. I did not run the reopen window (:485 vs :487); that part is from reading.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp03/review-apple && ./mac_run | sed -n '/^M10/,$p'

**Suggested fix.** Call watch_.Start(device_, ...) before BuildUnit, since device_ is known at :286. Alternatively, after watch_.Start or Retarget, run RefreshRoute() once more and post CHANGED if it returns true; that check is cheap because PublishDeviceInfo returns false when nothing changed. Both run under control_ on the open path, so the listener's dispatch_async_f simply queues behind.

**Verifier (corrected claim).** On macOS only, the endpoint read and the start of change detection are in the wrong order, so a change in between is missed. Open reads and publishes the endpoint at coreaudio_output_device.cpp:290 (BuildUnit), then :211 (RefreshRoute), then :167 (MacQueryEndpoint). Only after that does watch_.Start at :300 set the forward function and install the device listeners.

The two open paths differ slightly:
- Chosen device: no data-source or layout listener exists while the read runs.
- Default-follow device: RefreshRoute's watch_.Retarget at :156 does add the device listeners before the read. They forward nothing, because MacDeviceWatch::Listener checks `fn_ != nullptr` (macos_device_watch.cpp:43) and fn_ is still null. Start then removes and re-adds them (:62, :72).

The reopen path has the same window, between BuildUnit at :485 and watch_.Retarget at :487.

A data-source change (ispk to hdpn) or a preferred-layout change inside the window gives no event. On reopen, the CHANGED that is posted announces the stale kind.

The title's "never reported" is too strong. The stale info lasts until the next event that runs RefreshRoute(true) for that device:
- a data-source, preferred-layout, nominal-rate or buffer-size notification (even one where the value did not change);
- a default-output change, on the default path.

iOS does not have this window: StartObserving at :273 runs before BuildUnit. WASAPI does not either: the notification client is registered at wasapi_output_device.cpp:507 before OpenStream, and the id hash is set at :315 before the read at :316 (implementer decision 1).

The same window already existed for the format properties before WP-03 (979a121: BuildUnit :278 before watch_.Start :288, BuildUnit :464 before Retarget :466). The endpoint properties and the published kind are new in WP-03.

**Verifier (evidence).** Reproduced it myself. I copied the reviewer's fake HAL (fake_hal.{hpp,cpp}, mocksdk/; I read them, and they only model the calls the glue makes). I rebuilt the current worktree sources coreaudio_output_device.cpp, macos_devices.cpp and macos_device_watch.cpp with g++ into /home/user/sonus-refute/scratch/wp03/verify-apple/ and linked them with build/platform/libsonus_platform.a and build/base/libsonus_base.a. The reviewer's binary prints exactly the same output as my rebuild (`cmp` matched), so their result is not from stale code.

The hook fires right after MacQueryEndpoint's last read, which is the name read at macos_devices.cpp:241. Driver: /home/user/sonus-refute/scratch/wp03/verify-apple/verify_driver.cpp, run with `./verify_run`.

- **V1 (control), data source already 'hdpn' before Open:** default and chosen both give `gen 1 kind 4`. The read itself is correct.
- **V2 (the window), default device:**
  - `data-source listeners registered on dev 40 at the change: 1; queued items after Open: 0`
  - `events=[ ] now gen 1 kind 1`
  - then `an unrelated nominal-rate notification: events=[ CHANGED(gen 2 kind 4) ]`
- **V2 (the window), chosen device:**
  - `listeners ... at the change: 0`
  - `events=[ ] now gen 1 kind 1`
  - the same nominal-rate notification fixes it the same way
- **V3 (control), the same change after Open:** `CHANGED(gen 2 kind 4)`.
- **V4 (reopen), chosen device lost and back as id 72, data source flips during BuildUnit's read:**
  - `listeners on dev 72 at the change: 0`
  - `events=[ CHANGED(gen 1 kind 1) ] now gen 1 kind 1`, so the CHANGED announces the stale kind
- **V5 (the older format window), nominal rate changes in the same window:** `events=[ ]`.

Patched scratch copy (/home/user/sonus-refute/scratch/wp03/verify-apple/fixsrc/apple/coreaudio_output_device.cpp; the worktree is untouched):
- V2 then gives `CHANGED(gen 2 kind 4)` for both paths.
- V4 gives `CHANGED(gen 1 kind 1) CHANGED(gen 2 kind 4)`.
- The reviewer's scenarios M1 to M9 print identical output with and without the fix; only M10 changes, to CHANGED kind 4.

Not run: anything on real Core Audio. How large the window is in practice and whether the HAL delivers a notification that is in flight to a listener registered just after the change are from knowledge, not checked. The window is a handful of HAL property reads plus the listener registration.

**Verifier (fixAdvice).** Register the listeners before the first read, which is what iOS (:273) and WASAPI (decision 1) already do.

1. **In Open,** move `watch_.Start(...)` from :300 to just before `BuildUnit()` at :290. Pass `followDefault_ ? 0 : device_`, because device_ is only known at :286 for a chosen device. For the default path, RefreshRoute's Retarget at :156 then moves the device listeners onto the real device before MacQueryEndpoint reads it.
2. **On the BuildUnit failure exit,** add `watch_.Stop()` in the macOS branch.
3. **In the reopen path,** call `watch_.Retarget(device_)` right after `device_ = dev;` at :484, before `BuildUnit()`, instead of at :487.

A notification that arrives during the read is then queued through dispatch_async_f. It runs ProcessEvents after control_ is released, which takes the endpoint branch, runs RefreshRoute and posts CHANGED only if the published info changed. This also closes the older window for the format properties.

I checked this in the fake HAL:
- it reports the missed change as CHANGED with kind 4 on both the open and the reopen path;
- the reviewer's scenarios M1 to M9 are unchanged.

I would not take the reviewer's second option, a second RefreshRoute plus CHANGED inside Open: it would post an event before Open returns. On the reopen path, a second RefreshRoute after Retarget and before the existing PostEvent would also work.

### 指摘 apple-3: Unverified Apple facts and unbuilt paths are missing the UNVERIFIED( code markers that FINAL requires

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/macos_device_watch.cpp`:20
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** FINAL.md:438 requires unverified OS facts and unbuilt code paths to carry a code comment starting `UNVERIFIED(<what>):`, and WP-12 builds the acceptance report by grepping for them. The Apple glue has only three markers: bit/label names, the Apple-silicon data source, and the AVAudioSessionPort names. Several facts the new behaviour depends on have no marker:
(a) That the HAL notifies listeners on kAudioDevicePropertyDataSource and kAudioDevicePropertyPreferredChannelLayout in output scope and main element (macos_device_watch.cpp:20-21). The whole macOS endpoint-refresh path rests on this.
(b) That kAudioFormatProperty_ChannelLayoutForTag returns a description layout of at most 512 bytes (macos_devices.cpp:129-135).
(c) That AVAudioSessionChannelDescription.channelLabel holds Core Audio AudioChannelLabel values that the shared label table can use (ios_audio_session.mm:90).
(d) The unbuilt new paths in coreaudio_output_device.cpp: the publish in RefreshRoute (:152, :165-169), the endpoint branch (:507-510) and the iOS route plan (:437-456).
The WP-03 report lists these as UNVERIFIED or 'not built' in prose. The grep that WP-12 relies on will miss them.

**Evidence.** `grep -n UNVERIFIED platform/src/apple/*.cpp *.hpp *.mm` gives 3 hits: macos_devices.cpp:59, macos_devices.hpp:47, ios_audio_session.mm:48. The Windows files of the same package carry markers in the same style (wasapi_endpoint_info.cpp: 2, wasapi_output_device.cpp: 1). FINAL.md:438 reads: 'Unverified facts (OS constants not checkable here, unbuilt code paths) are marked in a code comment starting `UNVERIFIED(<what>):`; WP-12 collects them with grep'. The report's own table (reports/WP-03.md, 'Apple (no SDK here; every one UNVERIFIED ...)') names DataSource, PreferredChannelLayout, ChannelLayoutForTag and channelLabel.

**Reproduction.** cd /home/user/sonus-refute/wt/wp03 && grep -n 'UNVERIFIED(' platform/src/apple/*

**Suggested fix.** Add one-line `UNVERIFIED(...)` comments for each item at the lines above, for example: `// UNVERIFIED(HAL notifies DataSource / PreferredChannelLayout listeners, output scope): no macOS SDK or hardware here.` Also add one marker per unbuilt Apple branch in coreaudio_output_device.cpp so WP-12's count matches the report's 'Not built' list.

**Verifier (corrected claim).** FINAL.md:438 (§3 checklist) says unbuilt code paths and OS facts that cannot be checked here must carry a code comment starting `UNVERIFIED(<what>):`. Three parts of the finding hold against that rule. (a) and (c) are confirmed: two OS facts the new Apple behaviour depends on have no marker. One is that the HAL calls the property listener for kAudioDevicePropertyDataSource and kAudioDevicePropertyPreferredChannelLayout at output scope, main element (macos_device_watch.cpp:18-21 and :36-37). The other is that AVAudioSessionChannelDescription.channelLabel is an AudioChannelLabel (ios_audio_session.mm:86-91). (d) is confirmed: the new unbuilt Apple paths have no marker. These are RefreshRoute's publish (coreaudio_output_device.cpp:152, :165-169), the iOS route plan (:428-456), the macOS endpoint branch (:504-510) and FillRoute in ios_audio_session.mm:75-96. In the Apple directory, coreaudio_output_device.{hpp,cpp} and macos_device_watch.{hpp,cpp} have 0 markers. The only three markers in the directory are for the bitmap table, the Apple-silicon data source and the AVAudioSessionPort names. (b) is refuted: the code does not assume that kAudioFormatProperty_ChannelLayoutForTag returns at most 512 bytes. The brief set the 512-byte bound (WP-03 brief:119, 'larger -> labelCount = 0'), and the code checks the size at macos_devices.cpp:130 and :135 and returns no labels if it is larger. The bound also loses nothing: any layout the mapping can use (at most kMaxLayoutLabels = 16) needs at most 332 bytes. The impact is bookkeeping only. No behaviour changes, and the items still reach the acceptance report through other required inputs: the FINAL §4 matrix row 'Core Audio / AVAudioSession glue | review only (cannot compile) | everything', the FINAL §6 gaps, STATUS §6, the rows in the WP-12 brief §5, and the hardware checklist in the WP-03 report.

**Verifier (evidence).** All run in /home/user/sonus-refute/wt/wp03 (commit b8d8025):
- `grep -n 'UNVERIFIED(' platform/src/apple/*` gives exactly 3 hits: ios_audio_session.mm:48 (port names and availability), macos_devices.cpp:59 (bit and label names), macos_devices.hpp:47 (Apple-silicon DataSource). Per-file count: 0 in coreaudio_output_device.cpp/.hpp and 0 in macos_device_watch.cpp/.hpp. The only other mentions of 'not compiled' or 'no SDK' are macos_devices.cpp:60 (scoped to the bitmap table) and endpoint_logic.hpp:6.
- The full grep from the WP-12 brief (`grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h .`) finds no Apple marker beyond those 3. device_kind.cpp:430 (WP-02) marks 'AudioChannelLabel values' for macOS and iOS, but not the type of the iOS channelLabel property.
- FINAL.md:438 reads as quoted. The WP-03 report (lines 231-238) lists DataSource, PreferredChannelLayout, ChannelLayoutForTag and AVAudioSessionChannelDescription.channelLabel as UNVERIFIED, and line 242 lists every Apple file as not built. So the report says it in prose and the code does not.
- Checked against the code: macos_device_watch.cpp:20-21 adds the two listener addresses with plain comments only. In coreaudio_output_device.cpp, :152 is the iOS publish, :165-169 the macOS publish, :440-455 PlanIosRouteChange with the LostOnly and refresh branches, and :507-510 the endpoint branch. None has a marker.
- (b) was refuted with my own harness, /home/user/sonus-refute/scratch/wp03/verify-apple/layout_bound.cpp. It uses the worktree's pure endpoint_logic.hpp and a model of the SDK structs (12-byte header, 20-byte AudioChannelDescription; struct sizes from knowledge, not checked; the real code uses sizeof/offsetof). Output: 'count=16 needs 332 bytes ... LayoutLabelCount(512)=16'; 'count=17 needs 352 ... LayoutLabelCount=0'; 'count=26 needs 532 bytes (fits 512: no) ... 0'. Anything over 512 bytes has at least 26 descriptions and maps to no labels anyway. macos_devices.cpp:130 and :135 reject size > kLayoutBytes, so there is no silent assumption.
- The reviewer compares with the Windows markers. Those mark OS facts (wasapi_endpoint_info.cpp:98, :117; wasapi_output_device.cpp:447), not paths, and the Windows code is built (MinGW). The comparison does not change the result, but 'same style' only applies to the fact markers.
- Mitigation (from reading, nothing run): FINAL.md:471 (matrix: Core Audio / AVAudioSession 'everything' unverified) and FINAL §6 gaps ('every Windows / macOS / iOS behaviour on hardware'). STATUS.md §6 ('macOS / iOS のソースのコンパイル' 未確認). The WP-12 brief §5 rows ('Intel のヘッドホン端子 (データソース)', 'Audio MIDI 設定のスピーカー構成', 'FourCC とラベルの値を SDK と照合', iOS '形式が変わらない経路変更'). The WP-03 report hardware checklist (data source switching while running; 'Audio MIDI Setup ... -> PreferredChannelLayout notification -> CHANGED'; same-format route change; reason 7). WP-12 therefore loses no row; only the grep cross-check misses these items.
- The reviewer's harness in scratch/wp03/review-apple is not related to this finding (mac_combos / ios_driver), so I did not rely on it.
- Apple claims from knowledge, not checked: channelLabel is declared as AudioChannelLabel; the HAL notifies DataSource listeners at output scope.

**Verifier (fixAdvice).** Comments only, in the Apple files (WP-03 owns them):
(1) At macos_device_watch.cpp:18-21: `// UNVERIFIED(HAL calls the listener for kAudioDevicePropertyDataSource / kAudioDevicePropertyPreferredChannelLayout at output scope, main element): no macOS SDK or hardware here.`
(2) At ios_audio_session.mm:89-90: `// UNVERIFIED(AVAudioSessionChannelDescription.channelLabel is a Core Audio AudioChannelLabel): no iOS SDK here.`
(3) One not-built marker per unbuilt Apple path, or at least one per touched file. In coreaudio_output_device.cpp: at RefreshRoute (:139) for both publishes, at the iOS route plan (:428) and at the endpoint branch (:504). Also one at FillRoute in ios_audio_session.mm and one at MacQueryEndpoint / LayoutLabels in macos_devices.cpp, each saying 'not built: no Apple SDK here'.
Do not add a marker for the 512-byte bound. The brief chose it, the code checks it, and it loses nothing. An optional marker for the ChannelLayoutForTag call (the tag as specifier) is acceptable but not required. No code or test change is needed.

## 観点: logic（純関数のヘッダと文書、テストの強さ（変異）、Praesidium、報告の記述）

### 確かめて問題が無かったこと

Everything I ran is under /home/user/sonus-refute/scratch/wp03/review-logic/. The worktree was not modified and no git command was run in it.

1) Pure headers, derived from FINAL S1/S2, the brief and the WP-02 comments, then probed exhaustively. The probe is probe.cpp (binary: probe); it ran in 9.8 s with TOTAL FAILURES 0.
- Key filter: I tried all 2×2^32 pids on both fmtids, 2M random fmtids and all 256 single-bit flips. Exactly the 4 keys pass: AudioEndpoint pids 0, 3 and 8, and Device pid 14. Keys are compared by full value, not hashed, so two keys cannot be confused.
- HashEndpointId (FNV-1a-64, low byte first, bound 512, nullptr gives 0): no one-unit id hashes to 0. A collision between endpoint ids only causes an extra identical re-read; publish then returns false, so there is no CHANGED and no change is missed.
- DecideEndpointRefresh: 2160 cases including 0/249/250/251 ms, now==last, backwards clock and UINT64_MAX. The pending flag is never lost or invented. The function differs from the brief's unsigned formula only in 2^64-wrap cases, where it reads early. That is documented and harmless.
- EndpointRefreshWaitMs: checked at every ns from 0 to 260 ms. Always consistent with Decide, always minimal, never above 250.
- Also checked: NextInfoRefreshMaxNs (98 cases), ResetPropertyStoreFields/ChooseBus (100k random), KsJackEnumToByte (every int32), LabelsFromChannelBitmap (all 2^32 bitmaps), LayoutLabelCount, iOS counts, route decisions (reasons 0..4096 plus UINT32_MAX).
- RouteRefreshChanged with -0, NaN and inf behaves as documented, except that NaN-to-finite transitions do not count. The docs say nothing about NaN, and the OS is not expected to report a NaN latency, so I dropped this as a finding. Mutant A21 survives on this point.
- Route reason numbers (0 Unknown, 1 New, 2 OldUnavailable, 3 Category, 4 Override, 6 Wake, 7 NoSuitableRoute, 8 RouteConfig) and the kAudioChannelBit/Label table are from knowledge, not checked; they match the code.

2) Mutation testing.
- 53 header mutants plus 11 replays of the implementer's and tester's tables (mut/results.txt, mut/results_replay.txt).
- Survivors of both tests:
  - W09 (hash 0 not remapped): only reachable with a 2^-64 preimage.
  - W16 and W22 (backwards-clock guard dropped): equivalent except at the 2^64 wrap.
  - W30 (KSJACK 255 kept): equivalent.
  - A21 (NaN).
- All 11 replays were caught by both tests, which confirms the line numbers and claims in the report's mutation tables. The independent-test-only gaps are finding 3.
- Glue mutants are finding 1. ctest -R '^platform' passed 25/25.

3) Praesidium (Revisor 89ebdab) on b8d8025, in out.json, took 11m48s.
- Status passed, 0 findings, 162 native units checked and passed.
- nativeNotAnalyzed matches the report verbatim (6 OS .cpp plus the .mm).
- g++ -E fails on Linux for every one of the six OS .cpp units, so none of them passed as an empty translation unit.
- The 7 guarded OS headers are reported 'passed' while empty on Linux. The report's table discloses this, so it is not a finding.
- praesidium.json: 160 units, no duplicates, no .mm unit.

4) Report and STATUS §5 claims checked:
- Commit list and merges.
- Every MinGW header line citation (mmdeviceapi.h, devicetopology.h, functiondiscoverykeys_devpkey.h, devpkey.h, wtypes.h, propidl.h, objbase.h).
- GUID/IID constants.
- Test counts (18 implementer, 23 independent).
- The checklist: 33 of 33 lines are 未確認, and every item from the brief's checklist is present.
- The six UNVERIFIED markers are all cited.

5) Behaviour changes since 979a121, each required by the brief or recorded in the report:
- R-1 (recorded).
- No publish on a mediaLost channel switch (recorded).
- macOS latency-only CHANGED (decision 6).
- Endpoint branch (decision 7).
- Timed retry (decision 3).
- iOS latency-only CHANGED for reasons 0/3/5/6, which the brief's RefreshRoute return semantics require.
- Windows open latency taken from the topology read (brief).

Other checks:
- lastRefreshNs_=0 at start is harmless, because steady_clock on Windows counts from boot.
- Reopen clears the pending flag after a full read.

Nothing new to save to memory, and I did not use memory.

### 確かめていないこと

Not run:
- Windows runtime (no Windows machine and no wine). The WASAPI files were only compiled with MinGW headers, and differences from the Windows SDK and MSVC /W4 were not checked.
- Apple code (no SDK). coreaudio_output_device.cpp, macos_*.cpp and ios_audio_session.mm were not compiled, and finding 2's example mutants were derived by reading, not built.

From knowledge, not checked:
- AVAudioSessionRouteChangeReason values.
- kAudioChannelBit_*/Label_* values.
- That OnPropertyValueChanged's deviceId equals IMMDevice::GetId.
- That GetDeviceIdConnectedTo matches GetDeviceId.

Findings: none dropped for space. I reported 5 of the 8 allowed. Two candidates were downgraded to checkedAndFine:
- NaN latency semantics (A21): the docs are silent and the OS is not expected to produce NaN.
- Praesidium counting the empty guarded headers as passed: the report already discloses it.

Other limits:
- Glue mutants on the macOS/iOS files were not attempted, for lack of an SDK.
- WP-02's mapping was not re-reviewed, per the task.

### 指摘 logic-1: The glue's use of the pure decisions is untested: 12 single-line mutations of the WASAPI calls compile and no test catches them, including one that undoes R-2 and two that break D-226

- 重さ（指摘した側）: major
- 場所: `/home/user/sonus-refute/wt/wp03/platform/src/windows/wasapi_output_device.cpp`:452
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The header comments claim the opposite of what holds: wasapi_endpoint_logic.hpp:4 says "so the tested code is the code that runs on Windows" and endpoint_logic.hpp:4 says the same for Apple. The tests only cover the pure functions. The choices that make D-226 and the R-2 fix true are all in untested glue: which wake of the Run loop calls MaybeRefreshEndpoint, the streamRunning_ argument, the order of now and last, the needTopology=false argument on the render thread, Reopen clearing the pending flag, and setting the id hash. platform/CMakeLists.txt:35-48 compiles wasapi_*.cpp only under WIN32 and coreaudio_output_device.cpp only under APPLE, so no Linux test touches them. The report's R-2 'fix undone' demonstration (W24/W25 class) only undid the pure function. Undoing the fix at the call site (G01) passes every test.

**Evidence.** I ran /home/user/sonus-refute/scratch/wp03/review-logic/mut/glue_mutants.py. Each mutant is one line, compiled with x86_64-w64-mingw32-g++-posix using the build's flags plus -Werror. Output is in /home/user/sonus-refute/scratch/wp03/review-logic/mut/glue_results.txt. These compile: G01 `NextInfoRefreshMaxNs(oldMax, dt, !streamRunning_)` (:452, R-2 inverted); G02 now/last swapped at :441 (no rate limit); G03 drop `if (!streamRunning_)` at :533 (re-read in the notify branch on a running stream, not after a refill, which breaks D-226); G04 delete :536 (no re-read after a refill, so the change waits until Stop); G05 ReadEndpointRaw(...,true,...) (topology read on the render thread); G06 Reopen keeps propertyPending_; G07 no SetEndpointIdHash (no property change ever forwarded); G08 no PublishDeviceInfo at open; G10 wait computed with streamRunning=false; G11 ChooseBus(!busRead,...); G12 GenLocation<-PortConnection; G13 key filter inverted. G09 and G14 were rejected by -Werror (not viable). platform/CMakeLists.txt:35 `if(WIN32)`, :45 `elseif(APPLE)`.

**Reproduction.** python3 -I /home/user/sonus-refute/scratch/wp03/review-logic/mut/glue_mutants.py (writes objects under /home/user/sonus-refute/scratch/wp03/review-logic/mut/glue/G*/; needs mingw-w64). 'Survives the tests' follows by derivation from the CMake guards; the Linux tests were not run against these objects because none links them.

**Suggested fix.** Move the Run-loop wake policy into wasapi_endpoint_logic.hpp as a pure function, for example `EndpointWakeAction OnWake(WakeKind {notify, refill, timeout}, bool streamRunning, ...)`, and have MaybeRefreshEndpoint return its decision inputs. The glue then becomes a single dispatch. Test that re-reads happen only after a refill or with no stream running, and that the max is updated only for a running stream. Reword the two header comments (':4') to say what they actually show: the decisions are tested, the wiring is not.

**Verifier (corrected claim).** Narrower claim that holds: no test runs the OS glue's calls to the pure decisions. That covers which Run() wake calls MaybeRefreshEndpoint, the argument order and the streamRunning_ / withTopology arguments, Reopen clearing propertyPending_, SetEndpointIdHash, and the publish at open. A one-line mutant at any of those call sites compiles under MinGW -Werror and is caught by nothing. This is the level of checking FINAL.md §6 decided for this package, not a defect:
- WASAPI glue: "[mingw] compiles".
- Core Audio / AVAudioSession glue: "review only".
- Brief "Verification reality" and "No new test file".
- STATUS.md:226 lists which decisions were to become pure functions (hash, key filter, rate limit, bitmap, iOS route). The Run-loop wake dispatch is not on that list.

The code is correct at all 12 mutated sites. The documents already say the glue is not tested:
- The report says "What the logic tests do not cover: ... the order 'publish, then CHANGED' in the glue, the thread placement".
- os_glue_logic_test.cpp:3 says "the OS calls around them are not".

Two claims are wrong:
1. That the header comments "claim the opposite". wasapi_endpoint_logic.hpp:4 and endpoint_logic.hpp:4 say the glue calls these functions and not a copy, which is true. They do not say the glue is tested.
2. That "the choices that make D-226 true are all in untested glue". The wake policy as specified is already tested on a model: indep_os_glue_logic_test.cpp:314-385 simulates the brief's Run loop (notify only when not running, refill when running, timed wake only with no stream, re-open clears pending) and checks "never lose a change, never read twice in 250 ms". Only the step from that model into the glue is review-only.

What is left is a wording point. The R-2 entry in reports/WP-03.md:536 ("With the fix undone ... FAILED") undid only the pure half of the fix. Putting the call-site argument back to the pre-fix behaviour (`true`) compiles and fails no test, and that entry does not say so.

**Verifier (evidence).** What I reproduced (run):
- I copied the reviewer's script to /home/user/sonus-refute/scratch/wp03/verify-logic/mut/glue_mutants.py, pointed its output at my scratch directory, and added a G00 baseline and G01b. G01b is the R-2 fix put back at the call: `NextInfoRefreshMaxNs(oldMax, dt, true)`.
- Command: `python3 -I glue_mutants.py`. Result (results.txt in that folder): G00, G01, G01b, G02-G08 and G10-G13 compile; G09 and G14 fail with -Werror (unused variable / unused parameter). This matches the reviewer's file.
- I diffed each mutant against the worktree: every one is the stated single-line change at wasapi_output_device.cpp :315 :317 :427 :441 :445 :452 :521 :533 :536, wasapi_endpoint_info.cpp :143 :160, and wasapi_notification_client.cpp :64.
- The flags match `ninja -C build-mingw -t commands` (the script adds -Werror).

Why no test can catch them (derived and checked):
- platform/CMakeLists.txt:35 `if(WIN32)` and :45 `elseif(APPLE)` are the only places that add these sources.
- In the Linux build, `grep -c` over compile_commands.json and `ninja -t commands` finds 0 units for wasapi_* / coreaudio_output_device / macos_*.
- .github/workflows/ci.yml runs on ubuntu-24.04 only.
- platform_device_play_test exits 77 unless SND_DEVICE_TEST=1 is set.

Sanity check: `ctest -R os_glue` gives 2/2 passed on the unmutated tree.

Why it is not a defect:
- The actual code is right at every site. :452 passes streamRunning_. :441 passes (now=t0, last). :533 is guarded by !streamRunning_. :536 follows RenderAvailable. :445 passes false. :427 clears pending. :315 and :317 sit on the success path. :521 passes streamRunning_. endpoint_info.cpp:143/:160 are correct, and so is notification_client.cpp:64.
- FINAL.md lines 470-471 set the bar: "WASAPI glue | [mingw] compiles" and "Core Audio / AVAudioSession glue | review only". The brief at lines 15-17 and 175 says the same ("No new test file"), and the house rule says not to report what the brief decided unless the code is wrong.
- The report states the limit itself ("What the logic tests do not cover ... the order 'publish, then CHANGED' in the glue, the thread placement"), and os_glue_logic_test.cpp:3 says "the OS calls around them are not".
- STATUS.md:421 records that the orchestrator checked the R-2 call site by reading it.

The suggested fix would not close the gap. A pure OnWake() would still be called from untested glue, so the same class of mutant (wrong arguments, result ignored) would survive. Its properties are already tested on the model at indep_os_glue_logic_test.cpp:314-385.

**Verifier (fixAdvice).** No code change. The smallest correct fix is documentation:
1. In reports/WP-03.md at the R-2 "Test:" line (:536), add: "the call-site argument `streamRunning_` (wasapi_output_device.cpp:452) is review-only: replaced by `true` it compiles under [mingw] and no test fails". Add the same note for R-1's call in coreaudio_output_device.cpp.
2. Optionally make wasapi_endpoint_logic.hpp:2-4 and endpoint_logic.hpp:2-4 say it outright: "the glue calls these functions (no copy); the call sites themselves are only compiled ([mingw]) / reviewed, FINAL.md §6".
3. Optionally list the wake dispatch (wasapi_output_device.cpp:519-538) and the arguments at :441/:445/:452 on the hardware checklist, or mark them with an `UNVERIFIED(...)` comment so WP-12 picks them up.

Do not do the suggested OnWake refactor. The specified policy is already property-tested at indep_os_glue_logic_test.cpp:314-385, and the call of a new pure function would be just as untested. Actually testing the glue would need a WASAPI/COM mock or a Windows CI job, which FINAL.md §6 does not plan for. If wanted, raise it as a follow-up outside WP-03.

### 指摘 logic-2: The macOS ProcessEvents decisions (report decisions 6 and 7) stayed in the glue for a reason that does not hold, so they are untested

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/wp03/platform/src/apple/coreaudio_output_device.cpp`:508
- 反証の側の判定: confirmed、重さ minor

**Claim.** reports/WP-03.md:101-103 says the macOS bit decisions of ProcessEvents could not be separated 'without guessing an OS constant' because 'the bits are declared next to CoreAudio types'. That is not so. The MacWatchBits values are Sonus's own (macos_device_watch.hpp:24-28: kMacDefaultChanged = 1u << 0 ... kMacDeviceEndpoint = 1u << 4; the CoreAudio selectors appear only in comments). The decisions themselves take booleans: formatHandled (:494) and the endpoint branch `(bits & kMacDeviceEndpoint) != 0u && !defaultHandled && !formatHandled && !lost_` (:508). These are the latency-only CHANGED (decision 6) and the endpoint-only CHANGED (decision 7), behaviour WP-03 added, and no test pins them. Examples that nothing would catch: dropping `!lost_`, or using `RefreshRoute(true)` in place of `RefreshRoute(!lost_)`.

**Evidence.** platform/src/apple/macos_device_watch.hpp:24 `kMacDefaultChanged = 1u << 0,  // kAudioHardwarePropertyDefaultOutputDevice`, :28 `kMacDeviceEndpoint = 1u << 4`. coreaudio_output_device.cpp:494 `const bool formatHandled = (bits & kMacDeviceFormat) != 0u && (bits & kMacDefaultChanged) == 0u;`, :507-508. reports/WP-03.md:101-103 as quoted. Neither os_glue_logic_test.cpp nor indep_os_glue_logic_test.cpp names anything from ProcessEvents.

**Reproduction.** none, by reading. Not compiled: there is no macOS SDK here.

**Suggested fix.** Add `MacEventPlan PlanMacEvents(bool defaultChanged, bool followDefault, bool format, bool endpoint, bool lost)` to endpoint_logic.hpp in the same way as PlanIosRouteChange, call it from ProcessEvents, test it, and correct reports/WP-03.md:101-103.

**Verifier (corrected claim).** The finding holds as written, with two refinements.

(1) The decisions are only partly untested. The value of `refreshed`, i.e. RouteRefreshChanged (endpoint_logic.hpp:105-108), is tested by OsGlueApple.RouteRefreshResult and IndepOsGlueIos.RouteRefreshChangedIsPublishOrLatency. What no test covers is the macOS branch selection and the publish flag in ProcessEvents:
- `formatHandled` (coreaudio_output_device.cpp:494)
- `RefreshRoute(!lost_)` (:499)
- the `refreshed ||` term of the format branch's CHANGED condition (:500)
- the endpoint-branch condition with `!defaultHandled && !formatHandled && !lost_` (:507-508)

WP-03 added all of these; at 979a121 the format branch was `RefreshRoute(); if (period/rate changed) CHANGED` and there was no endpoint branch. coreaudio_output_device.cpp is not compiled on Linux, so no mutation in it can fail a test.

(2) The reason given in reports/WP-03.md:101-103 is wrong. The orchestrator's exception (prompts/b-implementer-WP-03.md:17-20, STATUS.md:226) allows keeping a decision in the glue only if separating it would mean "guessing an OS constant or bending the design". The MacWatchBits are Sonus's own values; the CoreAudio selectors appear only in comments. Being declared in an `__APPLE__`-only header is not that exception. The decisions are pure functions of five booleans, the same shape as PlanIosRouteChange.

**Verifier (evidence).** Checked by reading, in the worktree at b8d8025:
- macos_device_watch.hpp:23-29: the enum is `1u << 0` to `1u << 4`; the OS selectors are only in `//` comments. The file includes <CoreAudio/CoreAudio.h> and sits under `#if defined(__APPLE__)`, which is the only link to CoreAudio.
- coreaudio_output_device.cpp:494 `formatHandled`, :499 `RefreshRoute(!lost_)`, :500 `refreshed || PeriodFrames() != oldPeriod || ...`, :507-508 the endpoint condition. This is as the finding quotes.
- `git show 979a121:platform/src/apple/coreaudio_output_device.cpp`: the format branch was `RefreshRoute(); if (PeriodFrames() != oldPeriod || SampleRate() != oldRate) PostEvent(Changed)` and there was no endpoint branch, so this behaviour is WP-03's.
- reports/WP-03.md:101-103 says what the finding quotes, and decisions 6 and 7 are at :124-130.
- prompts/b-implementer-WP-03.md:17 says "write every decision that needs no OS type as a pure function"; :20 says to leave a piece in the glue only "if [it] cannot be separated without guessing an OS constant or bending the design".
- endpoint_logic.hpp contains PlanIosRouteChange(reason, mediaLost, channelsDiffer) (:97-100) but nothing for macOS events.
- `grep -n -i "kMac|ProcessEvents|formatHandled|defaultHandled|MacEvent"` over os_glue_logic_test.cpp and indep_os_glue_logic_test.cpp finds nothing. IndepOsGlueEndToEnd.MacChecklist only tests MapMacEndpoint.
- platform/CMakeLists.txt:45-48 compiles coreaudio_output_device.cpp only `elseif(APPLE)`, and `ninja -C build -t targets all | grep -c coreaudio` gives 0.

Ran:
1. `ctest --test-dir .../build -R '^platform_(indep_)?os_glue'`: 100% passed, 2 of 2. `--list` on both binaries shows 18 + 23 tests and none about macOS events.
2. My probe /home/user/sonus-refute/scratch/wp03/verify-logic/mac_events_probe.cpp. It takes the enum verbatim with `sed -n 23,29p` (no CoreAudio include) and copies the :494/:499/:507-508 expressions, with `lost_` and `followDefault_` as parameters. It compiles on Linux with `g++ -std=c++20 -Wall -Wextra -Wpedantic -Werror`. Over the 32 combinations of (Default, Format, Endpoint, followDefault, lost):
   - Dropping `!lost_` changes the endpoint branch in 4 rows (for example D=0 F=0 E=1 lost=1: 0 -> 1).
   - Using `RefreshRoute(true)` changes the publish flag in 4 rows (F=1 D=0 lost=1: 0 -> 1).
   So a table test would catch both of the finding's example mutations. The same probe shows an ordering trap for the suggested fix: with bits = Died|Endpoint and followDefault=false, `lost_` is false on entry but true at :508 (the died branch at :470-476 sets it). A plan computed on entry gives endpointBranch=1; the code's value at :508 gives 0.

Not run: any Apple code (no SDK here).

Side observation, by reading only, not run and outside this finding: the format branch can post CHANGED while `lost_`. RefreshRoute(false) still returns true when the latency changed (:177, RouteRefreshChanged). At 979a121 this already happened on a period or rate change; decision 6 extends it to a latency-only change. That contradicts decision 7's own reason ("a CHANGED while lost would announce a device that does not play"). A tested plan would have had to spell this case out.

**Verifier (fixAdvice).** Smallest correct fix:

1. In platform/src/apple/endpoint_logic.hpp, add a pure function of booleans, for example `struct MacEventPlan { bool formatRefresh; bool formatPublishes; bool endpointRefresh; }; inline MacEventPlan PlanMacDeviceEvents(bool defaultChanged, bool followDefault, bool format, bool endpoint, bool lost) noexcept`. It encodes :494, :499 and :507-508 exactly. It needs no enum, so nothing moves out of the Apple-only header. Optionally add `MacFormatEventAnnounces(refreshed, periodChanged, rateChanged)` for :500.

2. Call it in ProcessEvents at the point of :494, after the default / died / devices-changed branches, and pass the CURRENT `lost_`. Calling it on entry is wrong: Died|Endpoint would refresh and publish for a dead device. Use `plan.formatPublishes` in place of `!lost_` at :499.

3. Add an exhaustive 32-row table test to platform/test/os_glue_logic_test.cpp, as IosRouteChangePlan does. Show that dropping `!lost_` and using `RefreshRoute(true)` both fail it.

4. Correct reports/WP-03.md:101-103: remove the macOS item, or give a reason that is true.

While writing the table, decide explicitly whether the format branch may post CHANGED while lost (see the side observation) and note it in the report. No behaviour change is otherwise needed.

### 指摘 logic-3: The independent test predates the fix commit 24418cd, so the R-1 and R-2 decisions are pinned by the implementer's test alone

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/wp03/platform/test/indep_os_glue_logic_test.cpp`:1
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The independent test has no case for PlanIosRouteChange (R-1) or NextInfoRefreshMaxNs (R-2), both added in 24418cd. Mutants that change exactly the decisions the review fixed pass the independent test and are caught only by os_glue_logic_test.cpp:373-415, which the implementer wrote together with the fix. Two older gaps in the independent test: the 512-unit hash bound (W08) and a latency decrease (A19).

**Evidence.** /home/user/sonus-refute/scratch/wp03/review-logic/mut/results.txt (ASan/UBSan, -O1). Pass in indep and caught in impl: W24 'max: streamRunning ignored (R-2 undone)', W25 'max: streamRunning inverted', A11 'plan: reason-7 test removed', A12 'plan: LostOnly publishes', A13 'plan: reason 7 only without a channel switch (pre R-1)', A14 'publishInfo inverted', A15 'mediaLost ignored', A16 'switch / refresh swapped', W08 'hash: bound 512 -> 256', A19 'refresh: latency decrease ignored'.

**Reproduction.** python3 -I /home/user/sonus-refute/scratch/wp03/review-logic/mut/run_mutants.py (builds scratch copies of the two headers against both tests; results in mut/results.txt and mut/results_replay.txt)

**Suggested fix.** Have the tester extend indep_os_glue_logic_test.cpp from the documents (STATUS.md §5 R-1/R-2, brief) for PlanIosRouteChange (reason 7 with and without a channel change, mediaLost) and NextInfoRefreshMaxNs (running vs stopped). Also add a 513-unit id whose last unit differs, and a latency decrease case.

**Verifier (corrected claim).** Narrower claim that holds: indep_os_glue_logic_test.cpp was last changed in 0fc656f (03:21 UTC). That is before 24418cd (05:42 UTC), which added PlanIosRouteChange (endpoint_logic.hpp:97) and NextInfoRefreshMaxNs (wasapi_endpoint_logic.hpp:126). The independent test never calls either function. The only Linux tests that include the two logic headers are os_glue_logic_test.cpp and indep_os_glue_logic_test.cpp. So mutants that undo R-1 or R-2 (W24, W25, A11 to A16) pass the independent test. They are caught only by the implementer's OsGlueApple.IosRouteChangePlan (os_glue_logic_test.cpp:373-396) and OsGlueWasapi.RefreshMaxCountsOnlyRunningStream (:400-415). One older gap also holds against the brief: the brief says "published || latencyChanged" (WP-03 brief line 128), but IndepOsGlueIos.RouteRefreshChangedIsPublishOrLatency (indep:552-559) only checks latency increases, so A19 (a latency decrease is ignored) passes it. The implementer's test catches A19 at :364.

Refuted part, W08: the documents do not set a value for the endpoint-id hash bound. The brief says only "bounded loop" (brief:74-75, :221). The 512 is the implementer's own constant (wasapi_endpoint_logic.hpp:66), and only the implementer's test pins it (:138). The independent test deliberately checks the bound through the declared symbol. With n = kMaxEndpointIdUnits it checks: an unterminated n-unit buffer is read exactly to its end; an id of n+8 units hashes like its first n units; and n >= 64, since real ids are 55 units (indep:152-174). The notification side and the open side both hash through the same HashEndpointId (wasapi_notification_client.cpp:66, wasapi_endpoint_info.cpp:168). So a bound of 256 changes no documented behaviour, and W08 is not a gap against the documents. The suggested test with a 513-unit literal would pin an undocumented implementation constant.

Not a breach of the house rules either. STATUS.md section 1 requires two things: every fix comes with a test that fails without the fix (24418cd has one), and "an independent test is in" before completion (0fc656f). No rule requires the independent test to cover decisions made after it. The orchestrator's R-1 and R-2 decisions (STATUS.md:412-413, :421) assign the unit test to the implementer. I compared the implementer's expectations line by line with the decision text, and they match it. No behaviour is left unpinned, but the R-1 and R-2 behaviour depends on one test layer only, written by the author of the fix.

**Verifier (evidence).** I wrote my own harness, /home/user/sonus-refute/scratch/wp03/verify-logic/mut.py. It is independent of the reviewer's: gcc 13 with the build's Debug flags, no sanitizer, mutated copies of the two headers, both tests compiled from the worktree sources and linked against build/{tests,platform,base} objects. Results are in /home/user/sonus-refute/scratch/wp03/verify-logic/results.txt.

Command: python3 -I mut.py. Output:
- BASE: impl=pass, indep=pass
- W24 (streamRunning dropped from NextInfoRefreshMaxNs): impl=caught at os_glue_logic_test.cpp:403 "NextInfoRefreshMaxNs(0u, 5000000u, false) == 0u (lhs: 5000000)"; indep=pass
- W25: impl=caught at :403 and :405; indep=pass
- A11, A12, A13 (pre-R-1: reason 7 only without a channel switch), A14, A15, A16: impl=caught at :379, :380, :385-395; indep=pass in every case
- W08 (512 -> 256), W08b (-> 511), W08c (-> 1024): impl=caught only at :138 "kMaxEndpointIdUnits == 512u"; indep=pass
- A19 (oldLatency > newLatency term removed): impl=caught at :364 "RouteRefreshChanged(false, 100u, 100u, 0.02, 0.01)"; indep=pass

These match the reviewer's results.txt rows (ASan/UBSan, -O1).

History checks:
- git log on platform/test/indep_os_glue_logic_test.cpp shows only 0fc656f.
- git show --stat 24418cd shows that 24418cd touches only os_glue_logic_test.cpp among the tests.
- grep for PlanIosRouteChange, NextInfoRefreshMaxNs and IosRouteChangeIsLost in the indep test finds only IosRouteChangeIsLost (indep:532). The independent test pins reason 7 -> LOST only through IosRouteChangeEvent and IosRouteChangeIsLost (indep:528-550), not through the plan's channel-switch branch.

What the documents say:
- R-1 and R-2 decisions: STATUS.md:412-413.
- Latency rule: brief:128 "published || latencyChanged".
- Hash bound: brief:74-75 "bounded loop" with no number. The brief's "512" (brief:119, :227) is the Apple layout buffer, not the id hash.
- Meaning of infoRefreshMaxNs: platform_output_device.hpp:97 "on a running stream".
- House rules: STATUS.md:47-48.

Nothing was run on Windows or Apple. The glue call sites of the two functions (coreaudio_output_device.cpp:440, wasapi_output_device.cpp:451-453) are not exercised by either test and were outside this check.

**Verifier (fixAdvice).** No code change is needed. Optionally, in a tester follow-up or alongside the planned whole-diff refutation, add three cases to platform/test/indep_os_glue_logic_test.cpp, with expectations derived from the documents:
1. PlanIosRouteChange, from STATUS.md section 5 R-1: reason 7, for every mediaLost and channelsDiffer combination, gives LostOnly with publishInfo false. For the other reasons, the action follows channelsDiffer (SwitchChannels or Refresh) and publishInfo equals !mediaLost.
2. NextInfoRefreshMaxNs, from the DeviceStats comment and FINAL.md S2: a stopped stream never raises the maximum; a running stream raises it only to a larger read.
3. RouteRefreshChanged(false, n, n, 0.010, 0.005) is true, from brief:128 "latencyChanged".
Drop the suggested 513-unit literal case. The documents only require a bounded loop, and the independent test already checks "units past the bound are not read" against the declared kMaxEndpointIdUnits. This does not block marking WP-03 complete under STATUS.md section 1.

### 指摘 logic-4: The D-226 contract row still says the WASAPI re-read happens only right after a refill; the brief and the code also re-read when no stream is running, including on a timer

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/wp03/spec/interface/CONTRACTS.md`:615
- 反証の側の判定: confirmed、重さ minor

**Claim.** CONTRACTS.md:615 says 'バッファを満たした直後に 250 ms に 1 回まで' (right after a buffer refill, at most once per 250 ms), and FINAL.md:385 says the same. FINAL.md:426 says 'only right after a buffer refill'. The brief (wp/WP-03-platform-os-glue.md:225, 'only after RenderAvailable() (or with no stream running)') and the code also re-read in two more places: the notify branch when stopped (wasapi_output_device.cpp:533) and the rate limit's timed retry (:538, report decision 3). The behaviour is required by the brief and recorded in the report, so this is a documentation gap only. A reader of the contract would take the stopped-stream path for a violation.

**Evidence.** grep output: CONTRACTS.md:615 D-226 row as quoted; FINAL.md:426 'property changed — only right after a buffer refill and at most once per 250 ms'; wasapi_output_device.cpp:533 `if (!streamRunning_) MaybeRefreshEndpoint();                // nothing to refill: do it now`, :538 `MaybeRefreshEndpoint();  // the rate limit's timed retry (EndpointRefreshWaitMs)`.

**Reproduction.** none, by reading

**Suggested fix.** In whichever package owns the contract text (likely WP-12 or the orchestrator), add 'or at once when no stream is running (also as the rate limit's timed retry)' to D-226 in CONTRACTS.md:615 and FINAL.md:385/426.

**Verifier (corrected claim).** Confirmed, with two corrections. This is a documentation gap only; the WP-03 code is not wrong. The D-226 row (CONTRACTS.md:615) and FINAL.md:385 say the WASAPI property re-read happens on the render thread "バッファを満たした直後に 250 ms に 1 回まで" and that its longest duration goes into DeviceStats::infoRefreshMaxNs. FINAL.md:425-426 says "only right after a buffer refill", and FINAL.md:562 (row 9) repeats "After a refill". The code also re-reads in two places where no refill can happen: the notify branch with no stream running (wasapi_output_device.cpp:533) and the timed retry on WAIT_TIMEOUT with no stream running (:537-538). Both still go through the 250 ms limit in DecideEndpointRefresh.

Correction 1: only the notify-branch re-read is written in the brief (WP-03 brief :84, and the rule at :224-225 "only after RenderAvailable() (or with no stream running)"). The timed retry is NOT in the brief. It is implementer decision 3 (report :114-116, "not in the brief"). It fits inside the brief's rule, and the independent tester agreed with it (report :440).

Correction 2: the finding misses a second mismatch. Re-reads with no stream running are deliberately NOT counted in infoRefreshMaxNs (R-2 fix 24418cd; NextInfoRefreshMaxNs at wasapi_endpoint_logic.hpp:126-129; the header comment at platform_output_device.hpp:97 and FINAL S2 :410 say "on a running stream"). The D-226 sentence says the duration of every re-read it describes is recorded. So the suggested fix ("add 'or at once when no stream is running'" to the same sentence) would by itself make the contract say those durations are recorded too, which is a new contradiction.

**Verifier (evidence).** Checked in the worktree at b8d8025:
- CONTRACTS.md:615 (D-226): "WASAPI のプロパティの読み直しは描画スレッドで、バッファを満たした直後に 250 ms に 1 回まで行い、所要時間の最大を `DeviceStats::infoRefreshMaxNs` に残す".
- FINAL.md:385 says the same. FINAL.md:425-426: "only right after a buffer refill and at most once per 250 ms, timed into DeviceStats::infoRefreshMaxNs". FINAL.md:562: "After a refill, at most once per 250 ms".
- Brief WP-03-platform-os-glue.md:84 has `if (!streamRunning_) MaybeRefreshEndpoint(); // nothing to refill: do it now`. Brief :224-225: "only in MaybeRefreshEndpoint, only after RenderAvailable() (or with no stream running), never more than once per 250 ms". The brief's loop has no timed retry.
- Code wasapi_output_device.cpp: :533 `if (!streamRunning_) MaybeRefreshEndpoint();`; :537-538 `else if (r == WAIT_TIMEOUT && !streamRunning_) { MaybeRefreshEndpoint(); // the rate limit's timed retry`. The wait is shortened through EndpointRefreshWaitMs at :519-522. RenderAvailable returns early when the stream is not running (:364), so neither path follows a refill. MaybeRefreshEndpoint (:435-458) passes streamRunning_ to NextInfoRefreshMaxNs (:452).
- Report WP-03.md:114-116, decision 3: "Timed retry with no stream running (EndpointRefreshWaitMs, not in the brief)". STATUS.md §5, R-2: the orchestrator chose to count only re-reads on a running stream. That decision already takes for granted that re-reads happen with no stream running.
- WP-03's commits (ab1a7b1, b6804cb, 540e993, c64daae, 0fc656f, 24418cd) do not touch CONTRACTS.md or FINAL.md (checked with git show --stat). The D-226 text comes from the contract commit 6ff5b76 (WP-01, FINAL §1.8). The WP-12 brief :19 lets WP-12 change CONTRACTS.md, "final wording only".

What I ran:
- `platform_os_glue_logic_test --filter OsGlueWasapi`: 12 run, 0 failed.
- `platform_indep_os_glue_logic_test --filter IndepOsGlueRefresh`: 5 run, 0 failed.
- My own harness, /home/user/sonus-refute/scratch/wp03/verify-logic/stopped_reread.cpp. It models the stopped-stream path of Run with the real DecideEndpointRefresh, EndpointRefreshWaitMs and NextInfoRefreshMaxNs. Built with `c++ -std=c++20 -Wall -Wextra -Werror` and the platform/src, platform/include and base include dirs. Output:
  "read at 1000 ms (no refill), max=0" / "pending=1 wait=150 ms (timed retry)" / "read at 1250 ms (no refill), max=0" / "reads=2 infoRefreshMaxNs=0; with running stream wait=4294967295".
  So with no stream there are two re-reads and no refill, the 250 ms limit holds, and neither duration is recorded. With a running stream there is no timed wake-up (INFINITE), so on a running stream re-reads happen only after a refill, as the contract says.
- The Windows Run loop itself was not run (no Windows or wine here); I read it.

Severity: minor. No behaviour is wrong. The literal "only" in FINAL.md:426 and the D-226 sentence would lead a reviewer to call the stopped-stream path a violation, and would lead a reader to expect those durations in infoRefreshMaxNs.

**Verifier (fixAdvice).** Change the documents only, not the code, and not in WP-03: WP-03 does not own CONTRACTS.md. The orchestrator should do it, or WP-12 under its "final wording only" permission for CONTRACTS.md. Add one clause to D-226 in CONTRACTS.md:615 and FINAL.md:385, and the same meaning to FINAL.md:426 and :562. It must cover both parts: (a) with no stream running, there is no buffer to fill, so the re-read happens on the device thread when the notification arrives, or after waiting out the rest of the 250 ms. The once-per-250-ms limit still applies. (b) Only re-reads on a running stream are counted in `DeviceStats::infoRefreshMaxNs`, matching platform_output_device.hpp:97 and FINAL S2. A possible Japanese wording: 「ストリームが動いていないとき（満たすバッファが無いとき）は、通知を受けた時点か 250 ms の残りを待った時点で読み直す（250 ms に 1 回までは同じ）。所要時間の最大に数えるのは動いているストリームでの読み直しだけ」. Do not add only "or at once when no stream is running" to the current sentence: that would make the contract say those durations are recorded, which contradicts the R-2 fix.

### 指摘 logic-5: The hardware checklist does not cover several behaviours the code depends on: the endpoint-id match, friendly-name rename, R-1 with a channel change, and a route change while media services are lost

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/wp03/spec/handoff/device-adaptive-audio/reports/WP-03.md`:256
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** All 33 lines are 未確認, which is correct. Some behaviours that only hardware can confirm have no line. (a) OnPropertyValueChanged drops every change whose deviceId string does not hash equal to IMMDevice::GetId (wasapi_notification_client.cpp:66). No UNVERIFIED marker states this assumption, and nothing checks the negative case (a change on another endpoint gives no re-read). (b) The friendly name (pid 14, forwarded) renamed while running should give one CHANGED; there is no line. (c) The R-1 fix, reason 7 together with a channel-count change (LostOnly, no channel switch, no publish), is not separated from the plain 'Reason 7 -> LOST' line. (d) A route change while lost_ (kIosMediaLost) should publish nothing; no line. (e) UNVERIFIED wasapi_endpoint_info.cpp:117 (GetDeviceIdConnectedTo equals the topology GetDeviceId) is covered only implicitly by the Bluetooth A2DP line.

**Evidence.** reports/WP-03.md:254-293. The only 'name' mentions are 'enumerator name present?' (USB) and 'PKEY_Device_EnumeratorName' (A2DP). The iOS line reads '未確認 Reason 7 (no suitable route) -> LOST, the previous kind kept.' wasapi_notification_client.cpp:66 `if (!PropertyChangeIsForEndpoint(HashEndpointId(deviceId), open)) return S_OK;`. The six UNVERIFIED markers: ios_audio_session.mm:48, macos_devices.cpp:59, macos_devices.hpp:47, wasapi_endpoint_info.cpp:98, :117, wasapi_output_device.cpp:447.

**Reproduction.** none, by reading

**Suggested fix.** Add checklist lines for (a) through (e). Add `UNVERIFIED(OnPropertyValueChanged's id string equals IMMDevice::GetId)` at wasapi_notification_client.cpp:66. From knowledge, not checked: Microsoft documents pwstrDeviceId as the endpoint ID string.

**Verifier (corrected claim).** The narrower true statement is this. The 33-line hardware checklist (reports/WP-03.md:256-293, all 未確認) covers every item the brief lists under "Report back 3". It has no line for renaming an open endpoint. That rename should republish the name and post one CHANGED, but it only happens if Windows sends OnPropertyValueChanged with PKEY_Device_FriendlyName (pid 14), which nothing here confirms. Separately, no UNVERIFIED comment records that OnPropertyValueChanged's id string equals IMMDevice::GetId. Neither is a gap against FINAL.md, the brief or the house rules, and no code is wrong. Sub-claims (c), (d) and (e) do not hold as gaps. Sub-claim (a) holds only in the narrow sense that no line names the id match: the existing "Same while stopped" line already depends on it.

**Verifier (evidence).** Checked in the worktree at b8d8025.

Facts that hold:
- The checklist has 33 lines, all 未確認 (command `sed -n 254,293p reports/WP-03.md | grep -c '^- \[ \] 未確認'` gives 33).
- wasapi_notification_client.cpp:66 is exactly as quoted.
- grep finds UNVERIFIED in WP-03's files only at ios_audio_session.mm:48, macos_devices.hpp:47, macos_devices.cpp:59, wasapi_endpoint_info.cpp:98 and :117, and wasapi_output_device.cpp:447. None of these covers the id match.
- No checklist line covers a rename. The name is part of DeviceInfo equality (device_info.hpp:40,45). MaybeRefreshEndpoint (wasapi_output_device.cpp:435-458) posts CHANGED whenever PublishDeviceInfo returns true, so a rename only gives CHANGED if the OS notifies pid 14. From knowledge, not checked: renaming in mmsys.cpl writes PKEY_Device_DeviceDesc (pid 2), and FriendlyName is derived from it, so whether pid 14 is notified is unknown.

Where the finding does not hold:
1. No document requires these lines. The brief (WP-03-platform-os-glue.md:205-218) fixes the checklist content, and every listed item is present at report:256-293. FINAL.md §3:438 limits UNVERIFIED markers to "OS constants not checkable here, unbuilt code paths". The id match is neither: the path is compiled by MinGW, and the match is a documented API contract. From knowledge, not checked: Microsoft calls both pwstrDeviceId and GetId's result "the endpoint ID string". The MinGW header uses the parameter name pwstrDeviceId (mmdeviceapi.h:263,288). The not-run status is already recorded: report:245-246 lists OnPropertyValueChanged and EndpointIdHash, and report:97 and :500 list "notification delivery". FINAL.md §6:541 marks every Windows/macOS/iOS hardware behaviour 未確認 anyway.
2. (a), positive case: already covered by report:268 ("Same while stopped (opened, not started): change appears within about 250 ms"). In Run() (wasapi_output_device.cpp:513-539), a stream that is not running is not polled. The only path that can publish a change is TakePropertyChanged followed by MaybeRefreshEndpoint, which is reached only when OnPropertyValueChanged passes the hash test at :66. So an id mismatch would make that line fail.
3. (a), negative case: unit-tested. I ran `platform_indep_os_glue_logic_test --filter AnotherEndpoint`: IndepOsGluePropertyKey.AnotherEndpointNeverSignals OK. If the filter failed open, the cost would be extra re-reads limited to one per 250 ms, with no CHANGED because PublishDeviceInfo returns false for identical info.
4. (c): after R-1, the expected result for reason 7 is the same with or without a channel change (endpoint_logic.hpp:97-99 returns LostOnly with publishInfo false; coreaudio_output_device.cpp:440-445 runs RefreshRoute(false) and posts LOST). So the line at report:291 ("LOST, the previous kind kept") already states the expected result for both. The decision for every reason × lost_ × channelsDiffer combination is unit-tested; I ran `platform_os_glue_logic_test --filter IosRouteChangePlan`: OK. STATUS §5:412 asked for this change to be recorded as "979a121 から変えた動き", not as a hardware line, and it is recorded at report:539-542.
5. (d): this is the same pure decision (publishInfo = !mediaLost, coreaudio_output_device.cpp:440 and :442-447), and it is covered by the same test. A route change inside the short window between media-services-lost and reset cannot practically be staged on a device (from knowledge, not checked), so such a line could not be filled in.
6. (e): report:263 explicitly asks "is PKEY_Device_EnumeratorName present ... else the topology device id", which is the fallback that :117 marks. report:502 also lists it under 未確認. The reviewer's own text concedes it is covered.

The reviewer's scratch directory holds a mutation probe that is unrelated to this finding, which was made by reading only.

**Verifier (fixAdvice).** No code change is needed. Optional, report only:
- (1) Add one checklist line under Windows: "未確認 Rename the endpoint in the Sound control panel while it is open (stopped and running): one CHANGED with the new name? Which PROPERTYKEY does OnPropertyValueChanged deliver (pid 14 FriendlyName, or only pid 2 DeviceDesc)? Machine: / Result:".
- (2) Append to the "Same while stopped" line (report:268): "(only the property notification can surface this; a failure means the notification's endpoint id does not hash equal to IMMDevice::GetId)".

An UNVERIFIED marker at wasapi_notification_client.cpp:66 is optional and not required by FINAL.md §3, because the id match is a documented API contract on a compiled path. No lines are needed for (c), (d) or (e).
