# Decode rules backend

Decoded activity supplies facts; compiled predicates produce matches; policies
resolve independent effects. Evaluation performs no UI, audio, network, or
settings writes.

The UI uses one profile document containing built-in settings,
structured hidden-station entries, and custom rules. Built-in settings are configured on the simple Colors, Alerts & Filters
page (hosted in Settings with staged edits and in the standalone
Filters > Edit Filters, Colors & Alerts dialog with Apply and full audio
controls), while Advanced Rules (DecodeRulesDialog) holds only custom
PolicyRules and the live Band Activity preview. Quick toggles in the
Filters menu and Hidden Stations actions save directly to the active
profile.
A valid document is authoritative. The first load imports the previous
Configuration and Common keys and imports ignore.list into profile-scoped
hidden stations. Skip-only profiles keep those stations visible while
excluding them from automatic calling. The import keeps the older custom
rule order and retains the source keys and ignore.list for recovery.
A failed list read or profile write leaves migration pending so a later
load can retry. An unreadable document leaves
the source settings and Filters menu available for operation.
Recovery-mode switches are saved to the legacy Common keys. An explicit
rebuild saves a copy of the unreadable document in the profile before
recreating it from the legacy settings. A document in a newer format
requires a version that supports it.

Built-in definitions cover event-specific policies such as transmitted
rows and QSY, the two independent color channels, legacy alert dispatch,
and visibility and automatic selection. They populate the same inputs
used by the display, logbook classification, and filter implementations.
The custom matcher retains its own ordered rule budget. On a shared
decode, built-in filtering can still veto visibility, a custom background
overlays built-in colors, and a custom sound takes priority over the
Wanted and DX Call sounds in their dispatch path.

## Facts and reception context

`DecodeContextBuilder` builds message and station facts from `DecodedText` and
the captured `DecodeOperatingContext`. Band, mode, and RF frequency describe the
reception, including results delivered after a retune. Call candidates retain
message spans and roles so conditions concerning one station cannot borrow
another station's grid. Geography enrichment distinguishes DXCC identity from
the selected DXCC/WAE country display. Known geography does not require a known
DXCC parent.

Facts retain provenance. Missing data differs from a known false value. Lazy
status providers are available independently of highlighting checkboxes and
resolved values are reused within an evaluation. A scoped history query names
its dimension, worked or confirmed criterion, band, mode, grid precision, and
optional time interval. Its provider returns known/unknown status and source
identity. A provider must return unknown for unsupported queries; it must not
substitute worked status for confirmation or silently ignore requested scope.
`WorkedBefore::history_snapshot()` supplies indexed, read-only production worked
queries. `LogBook::match()` remains the compatibility adapter for existing UI
preferences; general queries never pass through it.

Entity identity is a typed key, separate from its display name. The current DXCC
namespace uses CTY primary prefixes; WAE prefixes occupy a different namespace.
An eventual ADIF-number mapping must be explicit. Primary subdivisions use an
ADIF DXCC country number and normalized subdivision code. A state abbreviation
without country qualification is unknown. Live subdivision enrichment is
injected into the context builder: neither historical callsign addresses nor
grid-to-state presentation supplies authoritative current location.

Band and mode selectors distinguish Any, CurrentReception, and Specific.
CurrentReception reads captured context. History modes use the ADIF mode/submode
pair produced by the existing logger (for example MFSK/FT4), while the legacy
Mode field retains the operating name. Recognized historical aliases such as
MODE=FT4 normalize to MFSK/FT4. Specific mode selectors otherwise distinguish
mode/submode pairs; missing subtype evidence cannot establish a negative for a
particular subtype. No family-wide digital-mode grouping is inferred.
Time selectors distinguish AllTime, TodayUTC, and a UTC
interval. TodayUTC rolls over at UTC midnight against injected evaluation time,
which production sets to the wall clock even for playback; intervals are half-open.
Legacy explicit scope fields remain supported, but conflicting typed and legacy
scopes are rejected. Missing current context cannot broaden a query to Any.

The query subject derives from the bound candidate and its requested dimension.
An entity worked on 20 m but absent on 6 m matches a false DXCC worked query with
band CurrentReception while receiving on 6 m. Any station in that entity on 6 m
satisfies the same entity query; a callsign query remains a separate question.
Memoization includes the resolved scope, subject identity, and snapshot revision.
Provider reloads invalidate later evaluations, not facts already captured.

Production history retains full grids, ADIF contact time where available,
mode/submode, source identity, and qualified DXCC/STATE evidence alongside legacy
projections. Subject indexes bound lookups to relevant evidence. Positive
evidence can establish a match from partial coverage. Absence becomes false only
when the requested dimension and scope have adequate coverage; otherwise it is
unknown. False means absent from applicable loaded history, never a claim that
unloaded or unrecorded contacts did not occur. Asynchronous publication and live
additions preserve the existing reload behavior.
After a failed supplemental import, valid records recovered from that file can
still establish worked evidence for rules while legacy highlighting ignores the
failed file.
Negative grid and subdivision answers require adequate in-scope location evidence;
native WSJT-X logs write no DXCC and STATE only for the RTTY exchange, making
subdivision history effectively unavailable for those logs, while positive worked
evidence still wins.
Unknown explanations identify missing country-qualified state, grid precision,
contact time, or scope evidence and unavailable sources where applicable.
Date-only and minute-only contact times retain their precision: a scope that
contains the entire possible period can establish a positive; partial overlap
cannot establish either a positive or a negative. Snapshot capture is constant
time. Index construction runs during background loading; live additions detach
retained snapshots before modification. Legacy lookups share the snapshot's
compatibility database. Time indexes use sorted compact vectors, built on the
loader thread, rather than a tree allocation for every timestamp. Missing-state
evidence retains an explicit ADIF country when present, so unrelated countries
do not prevent a negative subdivision result.

## Confirmation contract

Confirmation evidence identifies authority, status, optional date, source, and
revision. Dates remain date-only; an absent date is not invented. Policies have
stable identifiers and explicit accepted authorities. Confirmed evidence from an
accepted authority can satisfy a query even with partial coverage. Unsupported
policies, unavailable providers, and insufficient negative coverage yield
unknown, including under negation. Uploaded, worked, and confirmed are separate
states; these policies make no assertion of award credit.

The production provider has no confirmation evidence and confirmed queries stay
unknown. The injected confirmation provider is tested with differing policies
over the same evidence. This backend adds no confirmation ADIF ingestion,
authentication, service synchronization, or confirmation writing.

## Observation and service freshness

ReportedGrid names the current message's decoded grid. RecentDecodedGrid is an
explicit opt-in predicate with a required maximum age of at most 600 seconds;
legacy Grid continues to use only the current message. The optional observation
store retains at most 4,096 stations, expires old entries first, then evicts the
oldest. Keys include full normalized callsign, receiver, and session, preserving
portable suffixes. Only standard, non-low-confidence decoded sender grids enter
it, matching the established decoded-grid history admission policy. Logs and reused
facts cannot refresh it. Direct current reports take precedence.

Observation identity, reception start, captured sample-completion UTC, evaluation
UTC, and receive-period identity are separate. Freshness ages from the captured
audio endpoint, so long-period modes do not expire before decoding finishes.
Retained-audio redecode uses the original period and retained sample count.
Its mode, band, frequency, and playback provenance also remain captured, while
request controls independently govern stale-result rejection.
Renaming a configuration does not replace its receiver session or invalidate
retained reception; replacing the profile replaces MainWindow and its providers.
Redisplay does not advance the timestamp. Early and final decoder stages have
distinct observation IDs when their captured sample endpoints differ;
reevaluating the same acquisition keeps its ID and timestamp. Older reports
cannot replace newer ones; newer coarse reports discard old precision.
Equal-time inconsistent reports conservatively discard conflicting precision.
Future, expired, unidentified, and playback observations cannot supply recent
facts. A decode cannot borrow a grid observed after its own sample endpoint.
When the latest stored grid is later, the single-entry store returns Unknown
rather than reconstructing historical locations. Playback neither seeds nor
reads the live store; profile/session replacement clears it. Explanations retain
observation source, time, and grid
precision. The store is a bounded fact provider, not a station roster.
The sender-grid observation store is available to future rules. Production
receive paths collect grid history only for existing application features.

`LotWUsers::snapshot()` exposes availability, listing, optional last-upload UTC
date, revision, local directory modification time, load time, and refresh/error
status. Captured snapshots survive later publication. The last successful
snapshot remains available through refresh and failure. An unavailable directory
is unknown; a missing call in loaded data means not listed in that snapshot.
The existing age-filtered Boolean `user()` API keeps its behavior.

LoTWListed and LoTWUploadAge are independent predicates. Upload age uses injected
evaluation UTC and rejects future dates. Directory freshness is separate from
station upload age. This public activity data does not establish QSO
confirmation, willingness to confirm, or dates of uploaded contacts.

## Predicates

`RuleSet` compiles nested All, Any, and Not expressions. Each candidate-related
expression evaluates against one bound candidate; message-only expressions run
once. False dominates All, true dominates Any, and Not preserves unknown. Only
true produces a match. Explicit presence/missing predicates test availability.
Legacy flat conditions are compiled into the same evaluator.
Textual fields and zones accept single values or OR sets. Typed DXCC identity
and subdivision predicates accept corresponding typed sets. Nested expressions
still bind all candidate predicates to the same station.

GridWithin and GridIntersects operate on Maidenhead regions rather than string
ordering. A coarse locator wholly inside a requested region matches containment;
a disjoint locator does not; partial overlap is unknown. Containment tests each
requested region separately; it does not infer coverage by a union of smaller
regions. Intersection is an
explicit alternative. Geographic rectangles can cross the date line. Text
patterns and regex remain available for text matching. Invalid field/operator
combinations, malformed expressions, and oversized definitions are rejected.

Explanations identify the rule, candidate, expression node, outcome, and fact
provenance, including false and unknown outcomes. Rendering can use match spans;
a future preview can inspect the same evidence without executing effects.

## Actions

`PolicySet` binds predicates to actions with stable rule/action IDs. It compiles
once and returns proposals plus selected decisions. Higher priority wins;
equal priorities use declaration order. Visibility, reporting destinations,
notifications, foreground, and background resolve independently. Suppressing a
pane does not suppress reporting or notifications. Foreground and background
can come from different rules.

Actions explicitly target a decode or a bound candidate. Candidate actions
require a candidate predicate and a station binding. Invalid policies or invalid
bindings produce errors and no effects. Notification decisions are intents;
playback, mute, cooldowns, duplicate suppression, output devices, and reporting
retries belong to dispatch. Radio and protocol safety gates are not editable
user policies.

Policies may also produce semantic annotations without any effect action.
Categories cover needed entity, worked-but-unconfirmed, wanted subdivision, and
user-defined wanted status. Each result retains its station, subject identity,
dimension, resolved scope, contributing rules, and supporting explanations.
Identical results coalesce while retaining all contributing rules; independent
reasons coexist regardless of priority. An annotation contains no color and does
not execute notification or reporting. Priority resolves effects, not station
desirability. Category names describe a rule author's intended meaning; the
author must supply predicates that establish that meaning.
Annotation evidence is collected only for enabled annotation rules and retained
only for matches. It is separate from optional evaluation diagnostics, so
`explain=false` does not return unrelated explanations or diagnostic strings.
Evidence collection is bounded inside the evaluator; output and evidence budget
failures invalidate the whole plan atomically, preserving the existing failure
contract across effect channels.

The legacy visibility adapter uses the planner and caches compiled policies.
Existing bypass, Always Pass, ignore-list, recently-worked and special-mode
behavior is preserved by compatibility tests. Built-in highlight adapters keep
the existing color precedence and share context with custom highlighting.
Each orange/blue settings list compiles as one compatibility rule, with indexed
calls, prefixes, global exclusions and directional-CQ entries. Matching uses
the parsed sender and reported grid, plus the word immediately after CQ.
Unsupported prefixes do not disable other entries, and list size does not
consume the general evaluator's rule-count budget. Keyword Contains and
StartsWith checks preserve case and whitespace and ignore only empty entries.
Disabled lists are not evaluated. General rule validation limits remain
unchanged.

## Integration boundary

Settings and the Filters menu edit the same profile. Only one rule draft
can be active at a time. If radio recovery opens Settings during direct
editing, the Colors & Alerts page stays disabled. A failed initial write
leaves the legacy profile active and can be retried without rebuilding it.

Recent samples retain the receive context and pane routing. The preview
uses the live formatter and evaluates the draft without playing sounds or
consuming cooldowns. Only a visible Band Activity row gets a period
separator. Selection-only filters leave caller visibility independent of
automatic replies.

JTTY has separate receive presentation. Tracker rosters, maps, and general
last-seen state remain outside the bounded grid provider. County,
municipality, POTA, and SOTA models are deferred. Activation support will
need compound activation identity and scoped history.

## Validation

The rule suite covers legacy patterns, nested candidate binding, three-valued
logic, grid precision, scoped history memoization and invalid definitions. The
builder suite covers captured reception context and independent geography.
The action suite covers channel independence, precedence, candidate binding,
invalid policies and repeatable evaluation. Existing output-plan, highlighting,
MSK144 and country-filter suites protect compatibility.
Production history tests exercise scoped entity, grid, time, exact mode, source
coverage, subdivision qualification, reload/live-add, and captured revision
behavior. The observation store has separate deterministic clock, eviction, and
lifecycle fixtures. LoTW tests distinguish unavailable and absent data and verify
snapshot retention. Annotation tests protect independent reasons without colors.
