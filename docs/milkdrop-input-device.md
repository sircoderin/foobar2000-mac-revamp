# MilkDrop Visualizer: listening to an input device

Since 1.2.0 the visualizer can take its audio from a Core Audio input device (in practice BlackHole 2ch) while foobar2000 is paused or stopped. Code: `src/Integration/MVInputDevices.mm` (device list, microphone permission), `src/Integration/MVInputCapture.mm` (capture), `src/Core/InputSourceCore.h` (decisions, tested), wiring in `src/UI/MVVisualizerView.mm`.

## Why an input device and not other apps directly

macOS 14.2+ can record another process's output (Core Audio process taps, `CATapDescription`), which would make BlackHole unnecessary. It needs the system-audio-recording permission, and TCC reads the usage description for it from the host app's Info.plist (`NSAudioCaptureUsageDescription`). foobar2000 declares only `NSMicrophoneUsageDescription` ("Allow hosted plug-ins to record audio") and has the `com.apple.security.device.audio-input` entitlement. A component can't change the host's Info.plist, so the visualizer records through a microphone-type input, and other apps reach that input through a loopback device such as BlackHole fed by a Multi-Output Device.

The microphone permission is asked through `AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio`, only while the status is not determined. A change made later in System Settings is not announced to the app, so the status is re-read at every open attempt, every time the Listen menu opens, and whenever foobar2000 becomes the active app (`MVInputDevices` posts its change notification when the value changed, and the capture retries).

## Capture

- An AUHAL unit (`kAudioUnitSubType_HALOutput`): input enabled on element 1, output disabled on element 0, `kAudioOutputUnitProperty_CurrentDevice` set from the stored UID via `kAudioHardwarePropertyTranslateUIDToDevice`.
- Client format on the output scope of element 1: Float32 packed interleaved at the device's input sample rate and channel count (clamped to 1–8).
- Buffers are allocated once for `kAudioUnitProperty_MaximumFramesPerSlice` (at least 4096 frames); a larger callback is skipped.
- I/O-thread rules: no allocation, no Objective-C, no logging, no blocking lock. The callback renders, takes the peak (`milk::peakDb`), downmixes to stereo and appends under `try_lock`; when the lock is busy the buffer is dropped. Readers copy and clear (not swap), so the I/O thread's vector keeps its reserved capacity.
- `onStateChange` (open changed, sounding changed) is always delivered asynchronously and coalesced on the main queue. Calling it synchronously inside a state transition let a handler re-enter `setWantedUID:` and open a second unit, freeing the first unit's callback context while it was still running.

## Device list and liveness

- The list (devices with at least one input channel in the input-scope stream configuration) is refreshed by a `kAudioHardwarePropertyDevices` listener block.
- The open device has a `kAudioDevicePropertyDeviceIsAlive` listener. When it dies the unit is closed and the UID is marked dead. A driver reload (BlackHole after a coreaudiod restart) can bring the device back with the same UID and name and a new `AudioObjectID`, with no visible change to the list, so a list notification alone can't be relied on. While a dead UID is still wanted, a 2 s main-queue timer re-checks whether the UID resolves to a device whose IsAlive reads 1, and reopens it.

## Listener queue

Core Audio waits for a property listener block to return, and `AudioObjectRemovePropertyListenerBlock` waits for a delivery of that listener that is running or queued. With the main queue as the listener queue, removing the listener on the main thread during a delivery hangs foobar2000 for good: 1.2.0 did exactly that when the listened-to device died (IsAlive listener → close → remove the same listener; seen when BlackHole was uninstalled). Every listener is therefore registered on `MVCoreAudioListenerQueue()`, a private serial queue whose blocks only `dispatch_async` their work to the main queue. Remove a listener with the same queue it was added with.

## When the device is open

The view wants the device (`milk::shouldWantInput`) when one is chosen, the view is the active renderer and can draw (visible, not miniaturised or occluded), and foobar2000 has not been playing for at least `kInputOpenDelaySeconds` (1 s). The delay matters: foobar2000 reports a stop before every manual track change, and opening on that stop would flash the microphone indicator on each skip. Availability and access are left to `MVInputCapture`, which checks both, logs each failure once and retries on the device notification. Only the active view asks for the device and only it withdraws its own wish, so moving rendering between the panel and the window closes and reopens the device. With the setting at Nothing nothing touches `MVInputDevices` or `MVInputCapture` until the user opens the Listen menu or the Preferences page.

The input becomes the source only once it has sounded since it was opened (`milk::activity`); an open but silent input leaves the gate, the follower and the settle exactly as after a pause in 1.1.1.

While the input drives, the view must ignore the follower: it still holds a director for the paused track (`following` stays YES), which would otherwise suppress the timer, the beat cuts and the slow-preset skip, and draw the follower's dim and flash.
