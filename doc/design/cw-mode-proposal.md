# CW Mode in WSJT-X

> **Note.** This is the original proposal and the first response to it, kept as
> written. The plan in [`cw-mode.md`](cw-mode.md) supersedes it where they differ:
>
> - The Serial Number spin box is not repurposed. CW has its own WPM spin box
>   beside it, as suggestion 5 below recommends.
> - "CW at 15 WPM is ~80 ms per character" (suggestion 4) is the length of a
>   Morse *unit*. An average character, with its gap, is about 13 units, or
>   1.05 s at 15 WPM. The plan works from the corrected figure.
> - The JTTY page is shared without first extracting a mode-neutral live-entry
>   engine. A single `liveEntryMode ()` test marks the shared paths instead,
>   and the extraction is tracked in #995.
> - The CW-Rx/USB-Tx split has been confirmed by hand on an IC-7300MK2, but the
>   rig-control change is not yet written.
> - The Doppler-slewed audio tone (suggestion 2) is planned but not started.

I'd like to consider adding a CW mode to WSJT-X, especially to support CW EME QSOs with full Constant-Frequency-on-Moon (CFOM) Doppler control. Initially, at least, CW mode would be Tx-only; decoding of received CW would be "ear-and-brain," by the operator.

My initial idea is to build a UI for CW mode on MainWindow's JTTY page. F-keys, the corresponding F# buttons, and macros would have the same uses as in JTTY mode. A new set of default F-key text settings would be provided, keyed for typical CW EME use. The "Serial Number" spinner could re repurposed and relabeled as WPM, for selection of code speed in the range (say) 5 - 35 WPM.

We should make it possible to set a Split mode radio to CW mode when receiving and USB or USB Data when transmitting. CW would be generated as a keyed (and shaped) audio tone, default frequency 600 Hz.

Messages would be composed and sent from the keyboard, as in JTTY mode, with type-ahead, editing capability, etc. Text in the "send message" window would turn gray when frozen and yellow when sent, as in JTTY, but character-by-character rather than in JTTY frames. Transmitted text would also apprear character-by-character in the QSO Frequency window.

A basic text-to-morse conversion routine already exists in file lib/morse.f90, though it's not directly usable for character-by-character transmission.

Do these basic ideas make sense and seem feasible to you? Do you have any relevant suggestions, in advance of creating a plan?

## Yes — this makes sense and is more feasible than it might look

The reason is that the JTTY work already built most of what a CW mode needs, and it built it at the right level of generality.

**`JttyTxStream` is already a mode-agnostic PCM pump.** Its interface is `queuePcm(QByteArray samples, epoch, enqueueId)` plus `progress()`, `drained()`, `enqueueAccepted()` signals. Nothing in it knows about tones or symbols. CW can enqueue keyed-tone PCM through the same path and get the same progress reporting that drives your gray/yellow painting.

**The live-entry machinery generalises.** `m_jttyLiveEntryCommitted`, `m_jttyLiveEntryPending`, `clearJttySentText()`, the lock-guard that prevents editing already-sent text, `recallJttyTransmission()` for Ctrl+Up/Down — all of that is about *text*, not modulation. The painting granularity is the only thing tied to frames.

**CFOM needs nothing new.** `astroUpdate()` works from `m_operatingFrequency`, `m_hisGrid` and `m_transmitting`; the only mode test in it is `"Echo" == m_mode` for one parameter. A CW mode in split gets Doppler correction the same way Q65 does.

## Where the existing code will *not* help

**`gen_cw_wave.f90` is the wrong shape.** It computes `nspd = 2.048*fsample/ncw`, deriving speed from message length to fit a fixed 2.048 s buffer. That's right for a CW ID appended to a transmission and wrong for everything you want. Its *shaping* is worth keeping — three passes of `smo()` with `nadd = 0.002/dt` gives a ~2 ms raised envelope per pass, which is a decent key-click filter.

**`morse.f90`'s character set is too small.** Letters, digits, `/` and space only. Anything else returns `n=0` and silently encodes nothing — note `idat=0; n=0; return`, which drops the whole message, not just the bad character. For CW EME you'll want at least `?`, `=` (BT), `.`, `,`, `-`, and the prosigns. That's a table extension, but the silent-whole-message-drop behaviour needs fixing too.

**`TransmitSegment::sampleCount()` is `tones.size() * 1536`** — hardwired to 31.25 baud at 48 kHz. CW segments are variable-length, so `TransmitQueue` needs an explicit sample count rather than a derived one.

## Five suggestions

**1. Generate CW in C++, not Fortran.** `morse.f90`'s table is worth porting, but character-by-character keying with continuous phase, variable WPM and live Doppler is naturally a small C++ class next to `JttyPcmFifo`. It also makes it unit-testable the way `WaterfallCalls.hpp` is — pure logic, no Qt beyond core. Crossing the Fortran boundary per character buys nothing.

**2. Apply residual Doppler to the audio tone, not the rig.** This is CW's advantage over the digital modes. A CW EME over runs a minute or more, during which Doppler moves; the digital modes correct at sequence boundaries because they can. Since you're synthesising the tone, you can slew its frequency continuously and never click the rig mid-over. `m_fAudioShift` already exists for exactly this idea. I'd make that a design goal rather than an afterthought — it's the thing that makes CFOM genuinely good rather than merely present.

**3. Keep phase continuous across characters.** Each character enqueued separately must continue the oscillator phase from the last, or every character boundary becomes a click. The generator should own a persistent phase accumulator, not start at `phi=0` per chunk the way `gen_cw_wave` does.

**4. Decide the type-ahead buffering depth deliberately.** JTTY commits in 59-symbol frames (~1.9 s); CW at 15 WPM is ~80 ms per character. Enqueue one character at a time and you get fine-grained painting and fast abort, but a lot of small PCM chunks and tight timing. Enqueue a word and you get coarser abort. I'd suggest enqueuing per character but keeping a configurable lead of a few hundred ms — and I'd settle the abort semantics early, since "stop now" on CW usually means "finish the current character", not "cut the tone".

**5. Reconsider repurposing the Serial Number spinner.** JTTY has its own `sbSerialNumber_2`, and the recent `test_jtty_style_buttons` asserts the MyCall-prefix box lives in the same grid as it. Sharing one widget between two modes means its label, range and tooltip all become mode-dependent, and the JTTY tests reach into that layout. A separate WPM spin box on the same row, shown/hidden by mode, is cheaper than it sounds and avoids a class of bug.

## Two questions worth settling before a plan

**Is the shared JTTY page a help or a trap?** It gets you type-ahead, macros, F-keys and history for free, and operators already know it. But `mainwindow_jtty.cpp` is ~1500 lines keyed on `m_mode != "JTTY"` guards throughout. Adding a second mode through the same page means auditing every one of those. It may be cleaner to extract the live-entry engine into a mode-neutral class that both JTTY and CW drive — more work up front, much less entanglement later. Worth deciding now, because retrofitting is painful.

**CW-Rx/USB-Tx split is not currently expressible.** `Configuration::configured_mode()` returns one mode from `data_mode_` — USB or DIG_U. There's no concept of different rig modes for receive and transmit. You'd be adding a genuinely new capability to the rig-control layer, not just a mode. Given the Doppler path already requires split and already sets separate Rx/Tx frequency corrections, the plumbing is adjacent — but it's the one part of this proposal with no existing analogue, so I'd scope it carefully and consider whether a first version could ship with the operator setting the rig manually.

One last thought: "Tx-only, ear-and-brain decoding" is the right call for a first version, and it sidesteps the hardest part entirely. But it's worth deciding now whether the architecture should *leave room* for a receive path later, because that affects whether CW gets a decoder slot in `decoder_engine.f90` or stays purely a GUI/modulator feature. My instinct is to keep it GUI-side only for now and not reserve anything — but deliberately, rather than by default.