# A Tx-only CW mode for WSJT-X — plan

Companion to [`cw-mode-proposal.md`](cw-mode-proposal.md), which holds the original proposal and the
first round of discussion. This document covers the two questions left open
there — whether to share the JTTY page's GUI controls, and how best to put the radio into CW mode on receive with USB or USB-D on
transmit — and sets out an order of work.

Scope for a first version: **transmit only**, decoding by ear. CW is generated as
a keyed and shaped audio tone, with messages composed from the keyboard with
type-ahead and editing as in JTTY. A principal motivation is for CW EME with full
Constant-Frequency-on-Moon (CFOM) Doppler control. The audio tone will default to starting each over at 1500 Hz, with Doppler tracking of the audio tone during a transmission.

**Status (PR #994, draft, December 14):** CW is a registered mode with GUI controls on the JTTY page. It has its own Morse generator, WPM control, per-character transmit path, painting, Esc
handling and Tune tone. It is unit-tested, and two rounds of GUI checks
(no radio, VOX) are done. The receive-mode change
(section 2, below) and the Tx VFO offset (section 2a) are **written and used on the
air** with CW QSOs at W2PU on an IC-7300MK2, with WSJT-X in control of both VFOs.

Added on December 14, and **not yet exercised on a radio**:

- **Macro sets per mode** (section 1). CW has its own CQ, Answer and Chat,
  stored under `CwMacroSets`; JTTY's are untouched. The CW definitions ship
  empty, so the F-keys do nothing in CW until they are written.
- **The CW QSO fields.** WPM moved up to the Call next row, which CW does not
  use, and the row it left carries **Clear**, a three-character **Rpt:** report
  and a **Name:** field. `%Y` expands to the name. `%R` sends the report, or
  `55N` when the field is empty, rather than an SNR no CW decoder measures.
  A macro carrying `%R` records what it sent, and the log uses that rather
  than the field's later contents. Clear, and any change of DX Call, empty
  both fields and forget the recorded report.
- **Shift+F1 freed** from Help | Copyright notice, which had been shadowing
  the macro of that name in both modes.

**Still to do:**

- the CW macro definitions themselves: K1JT is writing them;
- a 1500 Hz Tx audio frequency at the start of each over (section 2a); CW
  currently keeps whatever Tx audio frequency was last set;
- two questions from section 2 that the on-air work has not yet reached: do
  Doppler corrections reach both VFOs when they carry different modes, and does
  the narrow CW filter stay on receive.

Settled, and not to be carried further:

- **The mode-change fault is fixed.** `c9fd7739f` made `requested_.rx_mode`
  consistent with `requested_.mode`; cold-start CW to FT8, FT4 and JT9 now set
  the Rx VFO correctly on the first change, as JTTY, JT4 and Q65 always did.
- **No CW decoder is planned.** Received CW is copied by ear. Nothing is
  reserved for a decoder in `decoder_engine.f90` or anywhere else; see
  section 5.
- **The Esc key click is not a concern.** An immediate stop can cut an element
  mid-tone, and K1JT judges that unimportant in practice.
- **A Doppler-slewed tone may be addressed later.** Step 5 of section 4 remains
  described there, but it is not required for CW EME on a rig that accepts
  frequency changes while transmitting; see section 2a.

## 1. Sharing the JTTY page

**Share the widgets. Do not share the guards.**

These are separable decisions, and only the second carries risk.

The JTTY page holds 16 F-key buttons plus the macro row, the Tx box and the
live-entry plumbing. Duplicating that in `mainwindow.ui` buys nothing and costs
two layouts to keep in step, two sets of object names, and a second structure for
`test_jtty_style_buttons` to parse. CW should use the same page, with anything
inapplicable hidden per mode.

Widgets are shared where they mean the same thing in both modes, and separate
where they do not. In particular there is a **new WPM spin box** beside the
existing Serial Number one, not a relabelling of it: CW mode hides Serial Number
and shows WPM, JTTY mode does the reverse. Sharing one widget would make its
label, range and tooltip mode-dependent, and `test_jtty_style_buttons` already
asserts layout facts about that grid.

The entanglement is in the C++, and it is measurable: on develop where this
branch starts there are **92 occurrences** of `m_mode == "JTTY"` or
`m_mode != "JTTY"` across `widgets/*.cpp` — 36 in `mainwindow.cpp`, 24 in
`mainwindow_jtty.cpp`, 13 in `plotter.cpp`, 11 in `mainwindow_jtty_receive.cpp`,
the remainder scattered. Each is a decision point that a second
mode on the same page must answer.

The failure mode to avoid is widening those tests to
`m_mode == "JTTY" || m_mode == "CW"` one at a time. It works, and it leaves no way
to tell which branches were considered for CW from those merely extended.

Instead there is a single predicate, `MainWindow::liveEntryMode ()`, and the
guards that genuinely mean "a keyboard-driven live-entry mode" use it. What
remains spelled `== "JTTY"` is then, by construction, the JTTY-specific set.
Done in PR #994. The refactor commit converted seventeen live-entry guards,
sixteen of them in `mainwindow_jtty.cpp`, and the CW commits converted more, most of them in
`mainwindow.cpp` when GUI testing showed F9 could not key CW (`5bf55a452`). As
of `a64b5999d`, 57 tests are still spelled against the `"JTTY"` string, 20 of
them in `mainwindow.cpp`, which now uses `liveEntryMode ()` 16 times. (Both
figures count the reversed form `"JTTY" != m_mode` as the 92 does; omitting it
gives 56 and 19.) Each one left that way is, by construction,
JTTY only, so CW does not take that branch. The rest of `mainwindow.cpp` is left
until on-air use shows whether CW needs any of it.

### What the F-keys are called

The button that opens the editor now reads **Edit F-key macros ...**, not "Edit
macros...". The shorter form collided with **Tx Macros** on the Settings tab,
which are a different feature, and with the `%M`-style macro tokens inside each
definition. The Guide already said "Function-Key Macros", so the button was the
one place out of step. Code vocabulary — `JttyMacroEditor`, `MacroLibrary`,
`macroSet` — is unchanged and still correct: these are macros, and the tokens
within them are macro tokens.

Shift+F1 is no longer a shortcut for **Help | Copyright notice**. A menu
shortcut wins over the main window, so it took Shift+F1 away from the macro it
names in both JTTY and CW. The menu item remains; only the accelerator is gone.

### Macro sets are per mode, not shared

**Written.** CW shipped using JTTY's macro sets unchanged,
which was right for getting the mode working and wrong as a destination. The
conventions differ: a JTTY contest exchange and a CW EME exchange have little in
common, and the `%N` and `%E` tokens that carry a serial number and a contest
exchange mean nothing in CW.

Two ways to fix it were considered. Adding a fourth set, with all four usable in
both modes, keeps one library but grows the button row and leaves every set
half-applicable. The alternative — keep three, and let their definitions differ
by mode — is better, and the implementation that falls out of it is simply **two
independent libraries, one per live-entry mode**.

- `Jtty::MacroLibrary` gains a settings group and a default set as
  construction parameters. JTTY keeps `JttyMacroSets`; CW gets `CwMacroSets`.
  Nothing migrates, so an existing user's JTTY macros are untouched.
- `MainWindow` holds one library per mode behind an accessor,
  `macroLibrary ()`, returning the one for `m_mode`. There are only sixteen
  references to `m_jttyMacros` to convert, across five files.
- `JttyMacroEditor` is told which mode's sets it is editing and says so in its
  title bar.

Three consequences are worth having rather than merely tolerating. User-created
sets become per-mode, which is right: a CW EME set is useless in JTTY. CW's
built-in sets carry **their own names** as well as their own contents — **CQ**,
**Answer** and **Chat**, where JTTY has Run, S&P and Chat. And the tokens that
are meaningless in CW simply never appear in its defaults.

Not offered: copying a set from the other mode. It is cheap to add if it is ever
wanted, and unnecessary until then.

`EnterRole` follows the corresponding JTTY set: CQ takes Run's, Answer takes
S&P's, Chat takes Chat's `Off`.

**Open.** The three CW sets ship empty: K1JT is writing the definitions, and
guessing at EME conventions would be worse than a blank.

This makes the User Guide's section 9.9 wrong where it says macro sets are
shared with JTTY; `cw.adoc` changes with the code.

## 2. CW on receive, USB on transmit

This needs new code. An earlier draft of this plan said most of it already
existed; that was a misreading of `HamlibTransceiver::do_mode`, corrected here.

`do_mode` takes **one** mode and, with a two-VFO rig in split, applies it to
**both** VFOs:

```cpp
// only change when receiving or simplex if direct VFO addressing unavailable
if (!(state ().ptt () && state ().split () && m_->one_VFO_))
  {
    ... rig_set_mode (target_vfo, new_mode) ...     // target_vfo = RIG_VFO_CURR: the Rx VFO
  }

if (state ().ptt () && state ().split () && m_->one_VFO_)   { ... }
else if (state ().split () && !m_->one_VFO_)
  {
    ... rig_set_split_mode (RIG_VFO_CURR, new_mode) ...     // the Tx VFO
  }
```

For a two-VFO rig, `one_VFO_` is false, so the first condition reduces to
`!(ptt && split && false)`, which is always true: the Rx VFO is set. The
`else if` then sets the Tx VFO. `rig_set_split_mode` is real and is used, but to
make both VFOs *agree*, not to let them differ. An operator who sets CW on the
receive VFO has it overwritten the next time WSJT-X prepares the mode.

### Tried by hand: the rig holds it

**Settled at W2PU on an IC-7300MK2.** VFO A and VFO B hold different modes — CW,
USB, USB-Data — and keep them across any number of Rx/Tx cycles. The asymmetric
split this mode depends on is therefore real on at least one current radio, and
the receive-mode change below is worth making. That test answered the first
question in the list below. The other two, Doppler on both VFOs and the CW filter
on receive, are not yet recorded.

The experiment, for anyone repeating it on other hardware: set
**Settings | Radio | Mode** to **None**. `configured_mode ()` then returns `UNK`
and `prepare_radio_mode ()` returns early without sending anything, so WSJT-X
never touches either VFO's mode. Put the rig in split by hand, CW on the receive
VFO and USB on the transmit VFO, and check:

- does the rig hold that asymmetric split across a transmit cycle?
- do Doppler corrections still reach both VFOs? `astroUpdate ()` computes
  `correction.rx` and `correction.tx` independently and requires
  `m_config.split_mode ()`.
- does the narrow CW filter stay on receive?

Where a rig will not hold it, no amount of code helps, and `Mode = None` with a
manual setup remains the honest fallback. Whether to detect that case or simply
document it is still open.

### The change

**Written: `16aeef713`.** Carry a **receive mode** alongside the existing one,
used only for the Rx VFO while the existing mode continues to the split call.
What was planned, and what it turned out to need, differ in two places; the
W2PU notes below record why.

- `Configuration` gains a configured receive mode beside `configured_mode ()`,
  defaulting to `UNK` so nothing changes for existing modes. CW mode sets it to
  `Transceiver::CW`.
- The transceiver command that carries a mode gains the second value. `UNK` means
  "as now": use the single mode for both calls.
- `do_mode` uses the receive mode for the `target_vfo` call when it is not `UNK`,
  and leaves the `rig_set_split_mode` call unchanged.
- Guard on `can_set_split_mode_`. **Not** on `!one_VFO_`, as first planned:
  that flag means "A/B present but no `get_vfo`", not "one VFO", and gating on
  it made the backend discard a correctly sent command on the IC-7300MK2.
- Readiness must be judged against the receive mode too, or the rig reaching CW
  stops matching `configured_mode ()` and transmit is refused silently.

The asymmetry only makes sense in split, so the receive mode should be ignored
when split is off, and the GUI should say why rather than silently doing nothing.

Much of the plumbing is already there and dormant. `TransceiverState` carries
`tx_mode_` separately from `mode_`, with `tx_mode ()` falling back to `mode ()`
when `UNK` (`Transceiver/Transceiver.hpp:153`); `send_transceiver (mode,
tx_mode, ...)` passes both; and `do_mode` already sets the split Tx VFO through
`rig_set_split_mode`. The reason nothing uses it is that the one caller supplying
a Tx mode passes `configured_mode ()` — the same value
(`Configuration::impl::dispatch_frequencies ()`).
CW would be the first caller to ask for two different modes.

### On the air at W2PU, 2026-12-11

Two CW QSOs, with the dial placed automatically. What it took, in the order the
faults surfaced, because each hid the next:

- **`state ()` is the rig's observed state**, not the command. Reading the Rx
  mode from it fed the rig its own mode back, and broke three existing tests
  that guard against sending a mode a compatible rig is already in. The
  commanded value travels as `TransceiverBase::commanded_rx_mode ()`.
- **`prepare_radio_mode ()` would not send it.** It returns early while the
  policy is Preparing, and again once the mode it tracks already matches --
  neither of which knows the *Rx VFO's* mode must change. Setting the override
  now sends directly.
- **`one_VFO_` does not mean one VFO.** It means A/B present but no `get_vfo`,
  which is the IC-7300MK2 (`rig_get_vfo: no get_vfo` in the rig log). Gating the
  override on `!one_VFO_` made the backend discard a correctly sent command.
  The enclosing guards already skip those blocks while keyed, which is the only
  time the current VFO is not the Rx VFO.
- **Readiness compared against the wrong mode.** Once the Rx VFO genuinely
  reached CW it no longer matched `configured_mode ()`, so the policy never
  reached Managed and `startTx2 ()` refused to key, silently. It now compares
  against `expected_rig_mode ()`.

**Still open.** Leaving CW for FT8 and returning sometimes leaves the Rx VFO in
the data mode; the same sequence through JTTY has always worked, and a repeat of
the identical FT8 sequence has both succeeded and failed. An ordering race, not
yet understood. A re-assert 250 ms after the mode change settles the end state,
but that treats the symptom.

Note what that re-assert does and does not cover. `applyCwReceiveMode ()` runs
only from `requestModeChange ()`, and its `scheduleModeRefresh` fires only while
that same mode-change operation is current, so the re-assert happens **once per
mode change into CW and at no other time** -- not on Tune, not on a band change,
not on a Tx/Rx cycle. Those are held by `commanded_rx_mode ()` travelling with
every command instead.

Two separate things to establish on the air, therefore:

- **Does the change land?** Switch into CW and see whether the Rx VFO reaches
  CW. This is the path the re-assert guards and the path the fault is on.
- **Does it stay?** Once in CW, run Tune, a band change and a series of Tx/Rx
  cycles without touching the mode. Nothing re-asserts here; it should hold by
  construction. If it does hold, the fault is confined to the mode-change path
  and the re-assert is the only thing propping that path up, which says where to
  look. If it does not, that is a second and worse fault -- the mode drifting
  mid-QSO -- and it comes first.

**A diagnostic that cannot be read is worse than none.** `LOG_WARN` writes to the
SYSLOG channel, which has no file sink by default -- only hamlib's RIGCTRL
reaches `wsjtx_syslog.log`. Two rounds of testing were spent reading an absence
of log lines as evidence. A `wsjtx_log_config.ini` with a SYSLOG `TextFile` sink
in the WSJT-X data directory fixes it; check the sink exists before trusting a
missing line.

### Testing it without a rig

Hamlib's dummy backends implement `set_split_mode`/`get_split_mode` and remember
per-VFO modes, which is exactly what this change needs to exercise. Two notes:

- **"Rig = None" is already the hamlib Dummy**, registered under
  `basic_transceiver_name_` in `HamlibTransceiver.cpp`. It is no use here,
  because `is_dummy_` then suppresses split handling, VFO resolution and more —
  "None" means no CAT radio, not a simulated one.
- **`Dummy No VFO` is deliberately hidden** from the rig list
  (`RIG_MODEL_DUMMY_NOVFO` in `HamlibTransceiver.cpp`), with a comment about users operating on the
  wrong frequency. It emulates the `one_VFO_` case, so it is the natural way to
  test the fallback above.

The way in is to run the dummy as a network rig — `rigctld -m 1 --vfo -vvv` (or `-m 6`
for Dummy No VFO) — and point WSJT-X at it with **Hamlib NET rigctl** on
`localhost:4532`. That drives the full CAT path with none of the `is_dummy_`
suppression, logs every command, and lets `rigctl -m 2 -r localhost:4532 \v`
and `\x` report the Rx and split Tx VFO modes live.

One caveat found later: via rigctld, `HamlibTransceiver` sets `one_VFO_ = false`
on purpose ("we are probably dealing with rigctld"), so the dummy cannot
reproduce the single-VFO-addressing path the IC-7300MK2 actually takes. It
exercises the mode plumbing, not that.

**Start rigctld with `--vfo`.** Without it, netrigctl drops the VFO from a
targeted command: `rig_set_mode` aimed at VFO B goes out as `M PKTUSB -1` and
lands on VFO A. On 2026-12-14 that put VFO A in PKTUSB on the second over and
made WSJT-X yield mode control ("Radio mode not ready") — a fault of the test
setup, not of WSJT-X. The split-mode command (`X`) was unaffected.

A CAT trace is the way to tell such cases apart. Add a `TextFile` sink with
`Filter="%Channel% matches \"RIGCTRL\" & %Severity% >= trace"` to
`wsjtx_log_config.ini` in the WSJT-X data directory, and read the raw
`write_block` lines for what actually went to the rig.

It cannot settle the frequency question of section 2a: the +1500 follows from how
a real rig maps its CW dial to the carrier, and the dummy models no such
convention. Dummy for the mode-setting, a second transceiver for the frequency.

### Why not key DTR or RTS instead

Considered and rejected.

A dit at 20 WPM is 60 ms. Keying a serial control line puts every edge through the
OS scheduler and, on any current setup, a USB-serial converter, which typically
batches at 1-16 ms and offers no jitter bound. Placing 60 ms elements with tens of
milliseconds of uncertainty is audible as poor sending. This is why WinKeyer-class
hardware exists: the timing is offloaded to a microcontroller precisely because a
PC cannot be trusted with it.

Audio-tone keying has the opposite property. Element boundaries are placed at
sample resolution in a buffer generated ahead of time, and the sound card clocks
them out: sample-accurate by construction. Envelope shaping comes with it, which
hard keying a line does not offer.

Keying a line would also forfeit CFOM, which is the reason for the whole exercise:
there is no tone to slew against Doppler. If external keying is ever wanted, the
right shape is a WinKeyer-style interface that accepts text and owns its own
timing — a separate feature, and one that gives up Doppler control.

## 2a. Frequencies: the dial, the tone and the pitch

Settled 2026-12-09.

**The convention on receive.** On most current rigs (Icom, Yaesu, Kenwood,
Elecraft), a VFO in CW mode displays the key-down carrier frequency, and a
signal on that frequency is heard at the CW pitch, often 600 Hz. The pitch is
the operator's setting on the rig, not ours. Two exceptions: CW-R puts the beat
note on the other side of the carrier, and a few older rigs display the BFO,
so their dial is off by the pitch.

**The transmitted tone starts each over at 1500 Hz**, not at the receive
pitch. The Tx VFO is in USB, where RF = dial + audio, so a 1500 Hz tone in
the middle of a typical 300-2700 Hz SSB passband leaves about ±1200 Hz
for the Doppler-slewed tone of step 5. That covers the change in Doppler over
any one over, at any band in use for EME; the larger change across a pass is
taken up by retuning between overs. An earlier draft said 600 Hz, taken from
the receive pitch; that was wrong for transmit.

**So the two VFOs differ by 1500 Hz.** For an intended RF frequency F:

- Rx VFO, CW mode: F, plus the receive Doppler correction.
- Tx VFO, USB: F - 1500 Hz, plus the transmit Doppler correction.

**The offset is written: `16aeef713`.** The shared `xit` of `setXIT ()` would
not do it: since `8a779c4b9` CW is excluded from that branch (see the W2PU
notes below), and an `xit` becomes `audioOffset ()`, which the tone generator
subtracts. Instead `setXIT ()` sets the Tx dial directly to `Rx dial - n` for a
Tx audio frequency `n`, so the carrier goes out at F.

- It applies only while the rig reports CW or CW-R on the Rx VFO
  (`cwReceiveModeActive ()`), whether WSJT-X put it there or the operator did
  with mode control off. With both VFOs in USB-Data, the arrangement of
  2026-12-10, there is no offset, which is right: the two audio offsets cancel.
- It follows the current `n`, not the over's starting tone. That is correct
  while the tone is fixed. Step 5 must keep it from tracking the slewed tone,
  and must check that Rig or Fake It split do not fight it.

Rigs that display the BFO in CW would need the pitch added as a per-rig
correction; that can wait until one turns up.

### On the air at W2PU, 2026-12-10

**Both VFOs in USB-Data, split, works and needs no offset.** K1JT made a 20 m
CW QSO that way: tune the other station's tone to 1500 Hz, transmit with Tx
audio at 1500 Hz, and you are zero beat with him. His signal is 1500 Hz above
the dial and so is yours, so the two offsets cancel. The User Guide now
documents this arrangement because it is the one that works today.

**Rx VFO in CW mode did not synchronise**, as section 2a predicted. The two
VFOs held their separate modes across T/R cycles — that part of the design is
confirmed — but with the Tx dial left equal to the Rx dial, a 1500 Hz tone
goes out 1500 Hz above the station being received. Predicted, not yet
measured; confirming the figure is the first thing to do with a second
transceiver available.

**`setXIT ()` stepped the Tx dial, and the tone with it.** Its split branch
sets `requested_xit = (n/500)*500 - 1500` for a Tx audio frequency `n`, and
that value becomes `OperatingFrequency::audioOffset ()`, which every tone
generator subtracts — `cwToneHz ()` and `execute_jtty_tones ()` alike. The dial
steps down and the audio steps up by the same amount, so

```
RF = Tx dial + tone = (Rx dial + xit) + (n - xit) = Rx dial + n
```

RF therefore always tracked the Tx audio frequency 1:1. An earlier version of
this section claimed the 500 Hz steps made RF jump; that was a misreading which
ignored the compensation, and the two test bands never differed in transmitted
frequency.

What the steps *did* change is the tone actually sent. For `n` = 600 the offset
is -1000, so the generator produced 1600 Hz. That is harmless for a digital
mode, where the tone is an implementation detail, and wrong for CW, where the
tone is the signal. `8a779c4b9` excludes CW from the branch: `audioOffset`
stays 0, the Tx dial follows the Rx dial, and the tone is the Tx audio
frequency as set. `RF = Rx dial + n` is unchanged.

**What the fix has to be.** `Tx dial = Rx dial - (starting tone frequency)`,
applied once per over rather than tracking the tone, since recomputing it
during the over would cancel the Doppler slew that is the point of CFOM.

## 3. What existing code gives us, and what it does not

**Reusable as is.** `JttyTxStream` is a mode-agnostic PCM pump:
`queuePcm (QByteArray samples, epoch, enqueueId)` with `progress ()`, `drained ()`
and `enqueueAccepted ()` signals, at 48 kHz. Nothing in it knows about tones or
symbols. The live-entry machinery — `m_jttyLiveEntryCommitted`,
`m_jttyLiveEntryPending`, `clearJttySentText ()`, the lock guard against editing
sent text, `recallJttyTransmission ()` — is about text, not modulation. Doppler
needs nothing: `astroUpdate ()` works from `m_operatingFrequency`, `m_hisGrid` and
`m_transmitting`, and its only mode test is `"Echo" == m_mode`.

**Not reusable.** `gen_cw_wave.f90` derives speed backwards from message length
to fit a fixed 2.048 s buffer (`nspd = 2.048*fsample/ncw`) — right for a CW
identifier, wrong for everything here. Its shaping is worth keeping: three passes
of `smo ()` at `nadd = 0.002/dt`.

**Needs extending.** `morse.f90` covers letters, digits, `/` and space only, and
an unknown character causes `idat = 0; n = 0; return`, dropping the whole message
rather than the offending character. CW EME wants at least `?`, `=`, `.`, `,`,
`-` and the common prosigns, and the silent-drop behaviour is a bug in its own
right. `TransmitSegment::sampleCount ()` was `tones.size () * 1536`, hardwired to
31.25 baud at 48 kHz; CW segments vary in length and need an explicit count.

## 4. Order of work

1. ~~**Establish what the rig will do.**~~ **Done.** An IC-7300MK2 holds CW on
   one VFO and USB on the other across Rx/Tx cycles, so the receive-mode change
   of section 2 was worth writing. It is now written and used on the air.
2. ~~**The guard refactor.**~~ **Done**, PR #994 (draft). `liveEntryMode ()`
   added and the seventeen live-entry guards converted; the eight JTTY-protocol
   guards and those in `mainwindow.cpp` left until CW made the answers
   concrete. Section 1 gives the count now.
3. ~~**The CW generator.**~~ **Done**, `12d8a6c49`. A header-only C++ class carrying the ported Morse table,
   a persistent phase accumulator, variable WPM and a shaped envelope. No Qt
   beyond core, unit-testable in the manner of `WaterfallCalls.hpp`. The extended
   character set and the whole-message-drop fix belong here. Generating in C++
   rather than crossing into Fortran per character is deliberate: nothing is
   gained by the boundary.
4. ~~**Wire it to the transmit chain.**~~ **Done**: `TransmitSegment` carries
   its own length, and per-character segments go through `JttyTxStream` with
   per-character painting. This needed CW to exist as a mode first; see
   section 4a.
5. **Doppler-slewed tone.** Not started. Only once the chain has been tested
   on air at a fixed frequency.

## 4a. Making CW a mode

Step 4 said "wire the generator to the transmit chain", which quietly assumed
CW already existed as a mode. It does not, and that assumption hid the larger
half of the work. This section sets out what registering the mode touches.

### What registration costs

Mode membership itself is cheap and entirely conventional:

- `models/Modes.hpp` — a `CW` entry in the `Mode` enum before the sentinel, and
  the matching string in `Modes.cpp`'s parallel array. The comment there warns
  the two must be maintained together.
- `mainwindow.ui` — an `actionCW` menu entry, and a mode button if CW deserves
  one beside FT8, MSK144, Q65 and Echo.
- `mainwindow_modes.cpp` — `on_actionCW_triggered ()` calling
  `requestModeChange ({"CW"})`, a `setupCW ()`, and a line in `configureMode ()`.
- `MainWindow::liveEntryMode ()` returns true for it.

`setupJTTY ()` is 54 lines and shows what a `setupCW ()` must establish: the
mode string, the checked action, `switch_mode`, `WSPR_config (false)`,
`VHF_features_enabled (false)`, the wide graph's mode, FFT size, `m_TRperiod`,
`m_hsymStop`, the decode headings. Much of that is receive-side and a Tx-only
mode may set it only to keep the rest of the program consistent. Which of those
lines CW actually needs is worth deciding deliberately rather than copying.

### What has no equivalent yet

Three things the generator cannot reach on its own.

**A transmit path.** JTTY's runs text through `Jtty::prepareTransmitText` and
`encodeTransmitText` into `EncodedTransmitSegment`s, then `execute_jtty_tx`
enqueues them. CW needs the same shape with the generator in place of the
encoder: text in, PCM and a sample count out, one segment per character, and
`TransmitSegment::samples` carrying the length — which is why that field now
exists.

**A progress mapping.** `Jtty::sentChars` (`JttyTransmitEcho.hpp:21`) counts
whole frames: it divides elapsed samples by `transmitFrameSamples = 59 * 1536`
and indexes `frameCharStarts`. CW has no frames. The equivalent is simpler —
walk the characters accumulating `characterSamples ()` until the total passes
the elapsed count — but it is a separate function, not a parameterisation of
the existing one. Both feed the same painting.

**A live-entry state.** `m_jttyLiveEntryPending` holds `{requestId, start, end}`
spans in the Tx box. CW needs the same bookkeeping. **Decided:** CW uses the
existing members as they stand. A parallel `m_cwLiveEntry*` set would duplicate
two PTT state machines and two drain paths, `JttyTxLifecycle` included; and
extracting a shared class first would mean designing its interface before
knowing what CW asks of it, since the frames-sent counter (since renamed
`m_jttyLiveEntryUnitsSent`) is already the
wrong shape for a mode that sends characters. The extraction follows once CW
transmits, tracked in #995 so it cannot be forgotten.

### The decisions this forces

The three open questions from section 5 all become concrete here. All three
are now settled: type-ahead below, abort and the mid-character display in
section 5 (abort was later simplified to an immediate stop).

- **Type-ahead depth — measured, see below.** One segment per character, and a
  commit threshold expressed in Morse units rather than frames.
- **Abort semantics — settled, section 5.** On CW, stopping usually means
  finishing the current character, not cutting the tone. Whatever is chosen decides what a
  part-sent character looks like in the Tx box, so it should be settled before
  the painting is written.
- **What the Tx box shows mid-character — settled.** JTTY paints a frame at a
  time because a frame is atomic. A character is atomic in the same way, so a
  character is painted only once fully sent. The display therefore lags the
  audio by up to one character, which at 5 WPM is over a second; that lag is
  accepted.

### Type-ahead depth: the measurement

An earlier draft of this plan said a character at 15 WPM is about 80 ms. That
is the *unit*, not the character. A character averages 13.82 units including its
inter-character gap, over the 44 characters `Cw::elements ()` sends, so it is an order of magnitude longer than that, and the
whole question looks different once the real figure is in front of you.

Three numbers bound it:

| | |
|---|---|
| `TxAudioQueue::defaultCapacity ()` | 2 880 000 samples, 60 s |
| `JttyTxStream`'s drain poll | 25 ms, so `feedJttyTransmitQueue` runs at up to 40 Hz |
| segments enqueued per feed | exactly one |

Against those, a CW character costs:

| WPM | unit | shortest `E` | average | longest `0` |
|---|---|---|---|---|
| 5 | 240 ms | 0.96 s | 3.32 s | 5.28 s |
| 20 | 60 ms | 0.24 s | 0.83 s | 1.32 s |
| 35 | 34 ms | 0.14 s | 0.47 s | 0.75 s |

Neither bound binds. The longest character, `0` at 22 units, is at the slowest
speed 8.8% of the
queue; the fastest speed asks 2.2 segments a second of a feed that can supply
40. The queue was never the constraint, so the choice is free to be made on
operating grounds — and on those, per character wins clearly:

- **First sound is immediate.** Buffering to a word boundary means nothing is
  heard until the space is typed. At 5 WPM a five-letter word is 17 s of audio
  the operator must type blind before anything goes out.
- **Abort stays tight.** Audio already queued cannot be unsent. Per character,
  at most one character is committed beyond what has been heard. Per word at
  5 WPM, up to 17 s is beyond recall.
- **Painting matches the ear.** Character-at-a-time echo is what a keyboard
  keyer shows, and `Cw::Generator::characterSamples ()` already provides exactly
  the mapping it needs.
- **The generator already agrees.** `appendCharacter` emits one character with
  its trailing 3-unit gap, and a space emits the extra 4 that make 7. One call,
  one segment, no splitting or joining.

### What the commit threshold should be

Segment granularity is only half of it. The other half is
`Jtty::shouldCommitForQueueDepth (queuedSamples, thresholdSamples)`, which
decides how much text leaves the editable region at a time. It is already
parameterised in samples with a default of one frame, so CW passes its own
number and nothing else changes.

That number should be in **Morse units**, not seconds, so it tracks WPM by
construction and the operator's sense of how far ahead the machine is running —
measured in characters, not milliseconds — stays constant across the range:

- commit when queued < **26 units** (two average characters)
- top up filler when queued < **13 units** (one), keeping the same 2:1 ratio
  JTTY uses between `samplesPerFrame` and `kJttyFillerLeadSamples`

| WPM | commit below | filler below | typing needed to stay ahead |
|---|---|---|---|
| 5 | 6.24 s | 3.12 s | 18 char/min |
| 15 | 2.08 s | 1.04 s | 54 char/min |
| 20 | 1.56 s | 0.78 s | 72 char/min |
| 35 | 0.89 s | 0.45 s | 127 char/min |

JTTY's own thresholds are 1.89 s and 0.94 s, so CW at about 17 WPM lands on top
of them. That is a coincidence, but a reassuring one: the behaviour the
JTTY live entry was tuned for is the behaviour CW gets at a typical speed.

Two consequences worth stating rather than discovering:

- At the commit threshold only two or three segments are ever queued, so the
  per-poll `O(segments)` walks in `remainingSegments ()` and `requestsOnAir ()`
  stay trivial however long the over runs.
- The right-hand column is the real limit, and it is a human one. A moderate
  typist keeps ahead to about 35 WPM; a hunt-and-peck typist falls behind
  above roughly 10. When the operator falls behind, filler silence extends a
  gap *inside* a word and the word is audibly split. Word-buffering would
  prevent that, at the cost of everything above. The better answer is the one
  the live entry already has: type into the Tx box ahead of PTT, and send what
  is there. Worth a line in the User Guide rather than a change to the code.

### Committing a word at a time

Revised after GUI testing, `3162fc1d0`. Segments are still one per character,
but CW now *commits* text a word at a time: each refill below the 26-unit
threshold releases one word, up to and including its space, rather than
everything typed ahead. A word with no space after it goes out once typing
pauses for 1.5 s, and the final flush when PTT drops commits everything.

The reason is the WPM control. Audio is rendered when text is committed, so
with the whole type-ahead committed at once a speed change waited until all
of it had been sent. Committed a word at a time, a change applies from the
next word.

This gives up two of the arguments above. First sound is no longer immediate:
nothing goes out until the first space or the pause. And Esc can no longer
recall everything not yet heard, because up to a word is committed beyond
what has been heard. In practice the operator types ahead before F9, so the
first argument rarely bites, and Esc stops at once anyway (section 5).

### Suggested order within 4a

1. ~~Register the mode and write `setupCW ()`.~~ Done, `deb4a068e`.
2. ~~Add the WPM spin box beside Serial Number.~~ Done, `cf5166f93`.
3. ~~The CW transmit path: generator to `TransmitSegment` to `JttyTxStream`.~~
   Done, `2f0b5a363`.
4. ~~The character-progress function and the painting that uses it.~~ Done,
   `62226d088`.
5. ~~Esc finishes the character being sounded.~~ Done in `ce3de1a32`, then
   dropped after GUI testing: Esc stops at once. See section 5.
6. ~~CW in the exclusive mode action group.~~ Done, `c7873fa09`.
7. ~~The Tune tone.~~ Done, `287c4c255`.
8. ~~1296.030 MHz as CW's default frequency.~~ Done, `f5cfc2446`.

Step 4 turned out to be mostly subtraction. The echo, the Tx-box highlight and
the on-air protection are all sample-based and already mode-neutral; what CW
needed was a count of characters where JTTY counts frames, and one fix so a
segment with no frame boundaries counts as sent once it has been heard instead
of never. The members that held the count are now named for what they hold
(`totalUnits`, `m_jttyLiveEntryUnitsSent`) rather than for JTTY's unit — the
first piece of the renaming #995 was waiting on CW to justify.

### GUI checks

First round on 2026-12-09, Windows, no radio (Rig None, PTT VOX), 20 WPM:

- Switching CW, JTTY and FT8 works.
- Tune toggles a steady tone at the current Tx audio frequency.
- Typed text keys with F9 and sends at the Tx audio frequency; characters
  paint as they go, the count rises, and the QSO Frequency pane echoes the
  over. The Lower case box sets the echo's case (capitals when unchecked).
- Esc stops at once (see section 5).

Bugs found and fixed in that round: F9 never raised PTT in CW (the Tx start
policy and a dozen `guiUpdate` checks knew only JTTY); a word typed before F9
waited for the diddle limit, about 25 s; the echo spaced every character;
the JTTY MyCall prefix applied to CW (CW now never adds it); the Rx/Tx state
label was blank in CW; Lower case did nothing.

Second round on 2026-12-10, same conditions, covering the rest of that list:

- Timing good at every speed from 3 to 35 WPM, and the speed may be changed
  mid-transmission; the change takes effect at the next word.
- Type-ahead and editing of text not yet sent behave as intended.
- F9 during an over finishes what is already typed, then drops to Rx. Esc stops
  at once with focus in the Tx box or anywhere else, including during filler,
  where the state label returns from Idle to Rx.
- F-key macros work as in JTTY.
- An over of more than a minute shows no drift, no gaps and no clicks between
  characters. A single unbroken "word" of several minutes sends correctly.
- The Characters: n/m label counts characters and advances as they are heard.
- Switching between CW, JTTY and FT8 works in both directions, and the WPM
  setting survives a restart.
- Keying with nothing typed drops PTT after the speed-dependent interval the
  diddle limit gives; the measured times match `kJttyMaxDiddleFrames`.
- Tune emits its tone at the Tx audio frequency.

Bugs found and fixed in that round: the silent state was labelled Diddle, which
means nothing in CW (now Idle); a WPM change did not reach the generator until
the next transmission, leaving the commit and filler thresholds sized for the
previous speed.

Found on 2026-12-14 with the dummy rig, and fixed in `36b68f4f7`: after a cold
start the first over went out with split off, on VFO A in CW mode, where the
audio tone makes no RF. The Tx dial offset waited for the rig to *report* CW
on the Rx VFO, and `setXIT ()` places a Tx dial only while monitoring or
transmitting, with Monitor off after the rig comes online. The offset now
applies as soon as WSJT-X commands CW on the Rx VFO, and CW places its Tx dial
whether or not Monitor is on. The CAT trace confirms split and the Tx dial are
set before the first PTT.

Also fixed that day (`520a878d9`): the macro-set buttons kept JTTY's names in
CW, so CW's CQ and Answer sets could not be selected, and the F-keys were
refreshed only at startup. The buttons now read CQ, Answer and Chat in CW.

Still unchecked at the GUI level: whether an Esc that cuts an element mid-tone
is audible as a key click (section 5). That one needs an ear on a real signal.

## 5. Decisions still open

- ~~**Type-ahead depth.**~~ Settled in section 4a: one segment per character,
  committing below 26 Morse units and filling below 13. Neither the 60-second
  queue nor the 40 Hz feed constrains the choice.
- ~~**Abort semantics.**~~ Settled: Esc stops sending immediately, as it does
  in JTTY. With one segment per character, both progress mappings --
  `Cw::sentCharacters` for the Tx box and its label, `Jtty::sentChars` for the
  echo -- show a segment only once it is fully sent, so a half-sent character
  never appears in either.

  `ce3de1a32` first made Esc finish the character being sounded, by deferring
  the abort to half an inter-character gap before the segment's end. GUI
  testing showed both Esc paths (Tx box focused: clear the box; elsewhere:
  Stop Tx) stop the transmitter before that deferral applies, and an
  immediate stop was judged good enough, so the deferral was removed.

  Open: an immediate stop can cut an element mid-tone, a hard edge that goes
  out as a key click. A few-millisecond ramp to silence on abort would fix
  it; deferred until it can be judged on the air.
- ~~**Receive later.**~~ Settled: **no CW decoder is planned.** This stays
  GUI-and-modulator only, with nothing reserved in `decoder_engine.f90` or
  elsewhere. Received CW is copied by ear, which is the mode's premise rather
  than a limitation of it.
