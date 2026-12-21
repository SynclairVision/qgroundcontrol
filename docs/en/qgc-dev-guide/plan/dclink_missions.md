# DCLink mission planning

QGC can edit, save and start named DCLink waypoint routes. The editor reads
shared saved revisions over MAVLink. The running DCLink planner admits and
tracks each execution.

DCLink owns the saved mission library. QGC and Maintenance use the same SQLite
library, so either client can create and edit a mission without the other being
present. QGC uses the running DCLink service over MAVLink; Maintenance invokes
DCLink's installed local filesystem helper without a runtime connection.
Helper edits are visible on QGC's next read/Refresh, with revision conflicts
preserving local work. Committed missions survive runtime shutdown; Maintenance
can still load and save while DCLink is stopped if WebMenu and the computer
remain running. QGC retains its local drafts until remote access returns.
The canonical data model and API belong in the shared
[mission contract](https://github.com/SynclairVision/message-definitions/blob/dev-0.8-qgc-missions/missions/README.md)
and [mission schema][schema].
This page specifies QGC interaction and state handling without redefining those
contracts. QGC and DCLink pin matching MAVLink definitions.

[schema]: https://github.com/SynclairVision/message-definitions/blob/dev-0.8-qgc-missions/missions/mission.schema.json

## Available transport interface

`SVBackend.missions` owns the mission-library client separately from flight
commands. It uses the DigiView MAVLink connection without requiring an autopilot
or an active aircraft. Open that connection to the router carrying DCLink.
The default peer is system/component `252/67`; `setPeer(systemId, componentId)`
selects a different explicit nonzero peer and clears its discovered session.

- `discover()` sends a capabilities query and returns its logical request UUID.
- `request(action, payload, requestId)` sends an advertised library operation;
  omit the optional ID for a new operation. An explicit retry uses its original
  ID and unchanged content after rediscovery confirms the same service boot.
- `finished(requestId, action, result)` supplies the complete verified logical
  response. Its `result` code describes the operation, and `data` carries the
  saved identity/revision, catalog or mission record. Create/update return
  metadata; use `missions.get` for complete content.
- `busy`, `available`, `serviceSession`, `capabilities`, `lastResult`, `error`,
  and `outcomeUnknown` supply asynchronous state. Availability requires verified
  discovery, not an aircraft heartbeat.

Library discovery, listing and loading are explicit. After discovery, QGC polls
execution status when advertised. The [wire profile][wire] defines addressed chunks, integrity,
session binding, stop-and-wait exchange retries and limits. Endpoint, sender or
peer changes cancel the current exchange without sending its content elsewhere.
No mission content is exposed until its complete reply is validated.
`cancelRequest()` abandons the current transfer; it is not a flight command or
an undo of a committed save. Cancellation after a mutation COMMIT preserves the
uncertain outcome until review or reconciliation.

If a mutation COMMIT was attempted and its response is lost, `outcomeUnknown`
stays visible through reads, reconnects and rediscovery. A reported storage error
also requires review. `uncertainOperation` preserves the UUID, action, original
endpoint and service session. A same-session retry can reconcile its retained
outcome; it is bound to the original identity and content. Other changes are blocked
until reconciliation or `acknowledgeOutcome()`, which represents an explicit
operator decision after reviewing fresh library state. It sends no request and
does not cancel or alter a saved mission. After a boot change an old mutation
identity cannot be rebound; a new mutation needs that explicit review.

The route editor uses this API without calling aircraft upload or changing
current flight-command controls or the target overlay.

[wire]: https://github.com/SynclairVision/message-definitions/blob/dev-0.8-qgc-missions/missions/mavlink.md

## Delivered route editor

In **Plan**, select **DCLink mission** beside the QGC logo. **Aircraft plan**
retains the existing aircraft planning controls and its separate plan. The
DCLink editor uses the same map and map navigation; only the destination's
route visuals and editing controls are shown. Receiving an aircraft plan does
not recenter a DCLink draft, and aircraft-change prompts wait until returning
to the aircraft destination.

Connect DigiView to the router carrying DCLink and select **Refresh**. Entering
the editor also attempts discovery when needed; there is no background polling.
The panel identifies the current host, port and DCLink system/component. No
aircraft connection is needed for authoring or library operations.

- The picker shows the shared library and marks unsaved work. QGC keeps edits
  on this device when you switch missions or close QGC. Entries from another
  DCLink retain their original destination.
- Select **New** to create a mission, or **More → Make a copy** to copy one.
  Edit the name and select **Save** to publish to the shared library. Later
  saves check the base revision first. Refresh Maintenance to see the saved changes.
- **Add waypoints on map** enables insertion until **Done adding** or point
  selection. Select a numbered point to drag it, edit coordinates, altitude
  above HOME or acceptance radius, move it **Up/Down**, or remove it. A selected
  point shows its acceptance circle. New points initially use a 30 m radius
  and the previous point's altitude, or 30 m for the first point. **Fit map**
  frames this mission's route and areas.
- **More → Import QGC plan…** validates the complete supported waypoint subset
  using QGC's `MissionItem` loader, then shows a conversion confirmation.
  Aircraft-default radii require confirmation of the editable positive radius.
  Unsupported content is listed and leaves the current draft intact. Import
  produces a new local draft and never saves or uploads automatically.
- **Delete…** confirms the name and removes the mission from the shared library
  and this QGC profile. **Discard…** removes an unsaved mission from this device.
  Refresh the other editor to see the updated library.

The implementation is localized in `DCLinkMissionEditor`,
`DCLinkMissionPlanImport`, the `UI/Plan/SVDCLinkMission*` components and the
Plan view/toolbar destination switch. `SVBackend.missionEditor` owns the model
for the application lifetime, independent of view creation and active aircraft.
The existing transport's strict JSON key check is shared with file import.

Drafts are atomically stored in `dclink-mission-drafts.json` in QGC's application
data directory, with mission content, saved base, destination and revision.
There is room for 50 local copies. QGC releases inactive saved copies as needed
and keeps unsaved edits until you save or discard them.
A failed/corrupt local store is reported and prevents remote changes rather
than overwriting the original file. The catalog is refreshed in consistent
pages, restarting once if another client changes it during paging. At most
10,000 catalog entries are assembled; an oversized or malformed listing is
reported without replacing the previous catalog.

Before a mutation is sent, its identity, complete payload, destination and
service boot are retained locally. Uncertain saves keep these details through
reconnects and restart, and block other mutations. **Retry original change** is
offered only in the same QGC process, source and DCLink boot. After either
application restarts, refresh and inspect the relevant saved library; explicitly
acknowledge that review before resuming edits. Discovery or a library read never
replays the mutation. A revision conflict offers **Reload** with confirmation or
**Make a copy**. Unsupported documents remain read only with their complete
content retained.

### Mission navigation backend

Under **Plan → DCLink mission → Mission settings → Navigation backend**, choose
**MAVLink** (the default) or **MyGGNav**. This selects guidance for the saved
mission, not a QGC preference or a global vehicle parameter. Changing the backend
preserves the mission's waypoints, rules, steps, repeats, areas, and other settings.
Save the mission before starting the selected revision in Fly View.

The selector requires fresh discovery advertising `mission_navigation_backend`.
Without it, the saved selection remains visible but cannot be changed. Saving a
document containing `settings.navigation_backend` also requires this capability,
alongside `mission_settings`, using the same save/retry gate as finish actions.
The optional JSON string accepts only `mavlink` or `myggnav`; absence means
`mavlink`. Selecting MAVLink removes this field and removes `settings` only if no
other settings remain. Unknown values or non-string values open read-only with
the complete document retained. Existing mission JSON RPCs carry the setting;
no MAVLink message changes are needed. DCLink checks execution support for the
selected saved revision at admission; QGC does not substitute the open Plan draft
or silently fall back to MAVLink.

### Run a saved mission

Set **Mission settings → Mission aircraft** in Plan. **Auto** uses the connected
autopilot and airframe. **PX4 Copter** and **ArduPilot Plane** restrict a saved
mission to that aircraft type. You can set this when creating an offline draft.

Start with an armed, airborne aircraft and fresh HOME and global position. Use
Hold or Position for PX4 Copter, or Loiter or Guided for ArduPilot Plane.
Plane supports MAVLink waypoint routes, repeats, messages, and two custom
commands at waypoint arrival. **Orbit waypoint** circles before continuing.
**Change altitude** climbs or descends by a signed offset from the saved
waypoint altitude, then continues. Set the waypoint acceptance radius larger
than the plane's Guided loiter radius and use **Hold / Loiter** as the finish.
MyGGNav, no-fly areas, alternative finishes, and unsupported steps block Plane
Start. Continue is available for eligible Copter runs.

Save the route in **Plan → DCLink mission**. In the
map-side **Fly View** command panel, open **DCLink Mission**. A single saved
route is selected automatically. If there are several, choose a route.
If QGC is connected to the aircraft reported by DCLink but another aircraft is
active, select **Select aircraft** with the reported system ID. When QGC has no
separate aircraft feed, the panel identifies the aircraft as connected via
DCLink. QGC sends mission requests to DCLink, which checks flight readiness
using its own aircraft telemetry. QGC needs a separate aircraft feed to show
the usual live flight instruments.

Select **Start mission…**, then review the name, revision, and aircraft before
selecting **Confirm Start**. The picker uses the current DCLink library.
If the chosen revision changes or is deleted, refresh the list and review
the selection before confirming again.

Rules with a named camera class require the model saved with the rule. Fly View
shows the requirement before confirmation if the camera model is different or
unavailable. Update the camera model or review the rule in Plan.

The Fly View mission panel and status strip show the running mission, revision and waypoint
progress separately from the draft. New saves affect the shared library, and an
admitted run continues with the original route. **Cancel run** requests Hold or Loiter
for that run. The usual aircraft controls require an aircraft feed in QGC. The panel
reports completion after the selected finish action hands control to the autopilot.

Under **Plan → Mission settings → After the last waypoint**, choose **Hold**,
**Autopilot Return (RTL)**, or **Go to waypoint 1, then Hold**. The final waypoint’s
rules finish first. Hold stays at the end of the route. The waypoint 1 option
flies one direct leg shown on the map and holds on arrival. It does not replay
rules. RTL uses the autopilot’s return and landing settings. **Completed · RTL
handed off** means the autopilot confirmed Return mode. If Return remains
unconfirmed, DCLink requests Hold and reports the failure.

Expand **Run history** in the same panel to see the latest eight rule decisions,
newest first. A row shows the rule number from the saved revision, its waypoint
or leg, the reason it matched or was skipped, and elapsed time in the run.
Choose **Update history** for a fresh snapshot. A match means the rule was
selected to run. Check the live status for the active step and the final outcome.
The history covers the latest run on this DCLink boot and is cleared when DCLink
restarts or a new run replaces it. Start, Cancel and routine status updates take
priority over history reads.

If status is lost, the strip shows that the run state is unknown. Refresh to
rediscover the runtime and review current status. For a lost Start or Cancel
reply, QGC reconciles a matching run report from the original service session,
or asks the operator to verify the aircraft and confirm review. A new Start
requires a new operator confirmation.

### Manual verification

1. Open both destinations without an autopilot. Confirm the original aircraft
   plan remains intact while DCLink points use the same underlying map.
2. Create a named route, add and drag points, change altitude/radius and reorder
   them. Save, refresh and reload; confirm values and point order remain.
3. Make and save a copy. Delete it and refresh both clients. Confirm the
   copy disappears from both and the original remains.
4. Edit a mission, switch entries or destinations, restart QGC and
   reopen it. Reconnect and verify it against the latest saved base before save.
5. Edit the same saved revision from Maintenance. Saving the older QGC draft
   must preserve local work and offer **Reload** or **Make a copy**.
6. Interrupt a save around its final commit. Refresh/retry the original change
   within the same session, or inspect the library after restart. Confirm no
   automatic replay, duplicate creation or unqualified Saved state.
7. Import a simple relative-HOME `.plan`, including zero/default radii. Confirm
   the radius preview. Reject explicit yaw, holds, complex patterns, terrain or
   absolute altitude, nonempty fence/rally content and duplicate JSON keys.
8. Disconnect or change the DigiView destination. Local edits must remain;
   remote actions must require discovery and a matching draft destination.
9. Add a waypoint rule with message, wait, and message steps and a leg rule with
   one message. Save in QGC, open the same revision in Maintenance, and verify
   the steps and trigger references. In PX4 SITL, start the saved route in Fly
   View and verify the countdown, message order and continuation. Cancel
   during a wait and verify that the route does not advance.
10. Add an **Anywhere on the leg** rule with a camera condition and an
    **At a percentage** rule at 50%. Save, then reopen both rules and verify
    their timing and class settings. In SITL, the Anywhere rule runs once when
    the camera reports a match on that leg. For a conditioned 50% rule, check
    that a match at the crossing runs the steps and a later match leaves
    them skipped.
11. Reorder or remove a waypoint used by the leg. Confirm QGC flags the
    rule and blocks Save until the reference is fixed.
12. Create a waypoint rule with a wait and a leg rule at 50% conditioned on a
    camera detection. Use **Show on map** on each card to check its location.
    Run the route in SITL without camera detections. Open **Run history** and
    verify the waypoint rule matched. Choose **Update history** after the
    leg reaches 50% and verify the other rule was skipped with a camera reason.
    Start a fresh run and cancel during the wait with the history expanded.
13. In Maintenance, give the active scan model a class label. In QGC choose the
    same name under **Only if → Camera sees an object** and save the route.
    Open it in Maintenance and confirm the label and steps. With the same
    camera model, check that Fly View allows confirmation when the aircraft is
    ready. Switch the camera to another model and confirm Start is blocked.
14. In the rule editor, expand **Reusable behaviors**, enter a name, and select
    **Save steps**. Open another rule or the Maintenance editor, select the
    behavior, and copy its steps. Edit the copy, save the mission, and remove
    the behavior from the library. Reopen the mission and check that the edited
    steps are still present. Try copying a wait to a leg rule and confirm the
    editor explains that the behavior requires a waypoint.
15. With a DCLink build that supports observation actions, create a rule with
    **Mark sighting**, **Capture image**, then **Loiter here**. Set
    the duration to 10 seconds. Save the mission and start it in SITL with a
    working onboard DigiView stream or a local test stream. Check the
    aircraft position on the Fly map. Open **Run history**, select **Update
    history**, and check the saved image name and completed duration. Check
    that the aircraft holds during observation and continues on its route.
    Repeat with **Cancel run** during observation and check that it goes to
    Hold. Repeat with the feed unavailable and check the capture error and
    Hold handoff.

## Planning destination and ownership

Plan presents an explicit **Aircraft plan / DCLink mission** destination. The
existing aircraft plan, map and aircraft controls retain their current behavior.
The DCLink destination uses a separate mission model and service connection;
**Save** must not call the aircraft **Upload** path.

The current `PlanMasterController` follows the active vehicle and uses its
mission, fence and rally managers. Its offline controller vehicle enables local
planning, but it is not a DCLink mission store. Reuse the existing map, waypoint
interaction and polygon/polyline editing components where useful. Keep DCLink
storage and execution separate from aircraft plan transfer.

The DCLink header identifies the selected connection and service endpoint.
The library, revisions and drafts belong to that source as defined by the
shared contract, not to `activeVehicle`. With multiple possible sources, require
an unambiguous selection before reads or writes. Changing the active aircraft
must not silently retarget a draft or save it to another DCLink service.

Authoring, local drafts and mission-library operations do not require an
autopilot. Service freshness and mission capabilities determine whether QGC can
read or save. Execution has separate vehicle and runtime prerequisites, shown as
an inline disabled reason. Mission editing must not inherit the current
vehicle-bound flight-command availability gate.

## Main screen

Keep the map visible, with a mission picker and a compact editor for the selected
item. The selected mission shows **Save** and **Delete…** beneath the editor.
Names are labels; distinguish duplicate names with a short mission ID only when
needed.

- **New** opens a named mission; the first **Save** creates it in
  the shared library.
- **Make a copy** opens a separate local mission. Its first save creates a new
  mission identity and preserves the original mission.
- Edit the name and select **Save** to rename the mission.
- **Delete** names the mission in its confirmation and follows the service's
  validation. A denied deletion shows the returned reason. Deleting a saved
  mission is not a flight cancellation action.

**Save** updates the shared library. Start a saved revision in Fly View. The
Plan editor shows whether the current mission has unsaved changes, and Fly View
shows the revision used by the active run.

The editor keeps the route visible and groups the optional **Rules** and
**Areas** in expandable sections. Each added feature requires a matching
DCLink capability before save. A mission containing unsupported features
opens read-only with its content intact.

## Route MVP

The first editor supports ordered waypoint routes: add points on the map, drag
them, reorder them in the list and edit the supported route values. Show waypoint
numbers for orientation, while preserving stable waypoint IDs across reorder.
References must not acquire a different meaning when displayed numbers change.
Expose each waypoint's acceptance radius, initially 30 m. The future execution
adapter must honor supported radii and preserve waypoint IDs, or block Start
with a reason. The existing executor does not yet preserve these values.
A route with no waypoints can be saved as a draft, but cannot execute.

Use the label **Altitude above HOME (m)**. The MVP stores explicitly
HOME-relative altitude; this is not height above terrain or AGL. A draft can be
authored without a current HOME observation. Execution readiness must verify the
required HOME reference through DCLink; QGC must not substitute its map elevation
or planned-home point for the vehicle's execution reference.

Import of a QGC `.plan` file is an explicit conversion into a local draft, not an
aircraft upload. Accept only the documented simple waypoint subset and supported
HOME-relative altitude representation. Before replacing the draft or saving
anything, list unsupported items or frames and reject the import. This includes
complex survey/landing patterns and mission commands or nonempty fence/rally
content for which the MVP has no mapping. Do not silently strip items or convert
AMSL/terrain altitudes. Full `.plan` roundtrip is a separate scope.

The initial conversion accepts only `SimpleItem` records with
`MAV_CMD_NAV_WAYPOINT` (16), `autoContinue: true`, and a HOME-relative frame
(`MAV_FRAME_GLOBAL_RELATIVE_ALT` (3) or its INT form (6)). Use QGC's existing
loader to obtain degree-valued coordinates and reconcile its altitude fields;
reject conflicting or non-relative altitude metadata.

| Waypoint input | Conversion rule |
| --- | --- |
| Param 1, hold time | Must be zero; timed holds require later support. |
| Param 2, acceptance radius | Positive metres map directly; zero needs an explicitly confirmed positive radius. |
| Param 3, pass radius | Must be zero; fly-through/turn-radius instructions are unsupported. |
| Param 4, yaw | Must be unspecified (`null` in the plan JSON). An explicit yaw, including zero, is unsupported. |
| Params 5–7 | Latitude/longitude in degrees and altitude above HOME; validate against the shared schema. |

For aircraft-default radii, offer 30 m as an editable suggestion and require
confirmation before completing import. Generate waypoint IDs for the new draft.
The conversion preview identifies the
result as a DCLink waypoint route and requires confirmation before replacing a
draft. It explicitly states that aircraft firmware/type, planned HOME and
aircraft cruise/hover settings are not applied; DCLink uses its admitted HOME
and configured execution profile. No aircraft-default radius or behavioral
command is silently replaced by a convenient value.

## Interaction and state

| Situation | Visible state and available interaction |
| --- | --- |
| No source selected | Edit a local draft; explain that read/save require a selected service. |
| Connected, empty library | Show **New**; the first save creates the first mission. |
| Loading | Show loading beside the picker/editor; preserve the draft until a complete result arrives. |
| Saved, no edits | Show the confirmed revision. Fly View can start it when the matching aircraft and runtime are ready. |
| Local edits | Show **Unsaved changes**; save needs a valid draft and fresh compatible service. |
| Stale/disconnected source | Show last-known library/revision; retain edits; disable remote save/start with a reason. |
| Leaving a mission with unsaved edits | Keep edits locally and mark the entry as unsaved. |
| Base revision changed | Preserve draft; offer **Reload** or **Make a copy**. |
| Save reply lost | Show outcome unknown; retain draft and request identity while reconciling. |
| Unsupported import | List rejected items/frames; preserve the existing draft and saved mission. |
| Editing while running | Show saved/draft and running revisions separately; save never changes the run. |
| Start unavailable | Keep authoring available and show the missing prerequisite in the Fly View mission panel. |

Local drafts must survive application restart and remain distinct from confirmed
DCLink revisions. Reopening a draft requires a fresh comparison with its service
revision before saving. A draft restored for one endpoint must not be silently
applied to another endpoint with a similarly named mission.
New drafts can start unbound; selecting a destination explicitly binds them.
Loaded drafts retain service, mission ID and base revision. A duplicate has no
saved identity or base revision until its first save.

After reconnect, refresh service state before deciding whether a save is safe.
Conflicts never overwrite newer content automatically. **Reload** confirms
discarding local changes; **Make a copy** preserves them in a separate mission.
An uncertain save uses the shared contract's reconciliation and retry rules.
Do not allocate another copy or start a mission to resolve uncertainty. A service
restart requires fresh reads and an operator decision before a new mutation.

## Waypoint and leg rules

In the DCLink Plan panel, expand **Rules** and choose **Add rule**. Each card
shows **When**, **Only if**, and **Do**, in the order DCLink evaluates them.
Use **Show on map** to locate the waypoint, leg, or percentage and any required
area on the route map. Use the card's **More** menu to reorder or remove it. Select
**Reach waypoint** or choose **On a leg** and select two consecutive waypoints.
On a leg, choose **Start of leg**, **Anywhere on the leg**, or **At a percentage**.
A whole percentage marks progress along the route from the first waypoint to
the second. For example, 50% is halfway, 0% is the start of the leg, and 100%
is when DCLink accepts arrival at the second waypoint. The percentage rule
checks once when that point is reached or crossed.
The editor displays waypoint numbers and saves stable waypoint IDs. Removing
a referenced point or changing a leg's order requires fixing the affected
rule before saving.

Under **Only if**, choose **Camera sees an object** to require a fresh,
classified detection. Select a class name from the current model or choose
**Any class**. The names come from the camera configuration used in Maintenance.
**Enter class ID…** keeps numeric conditions available. A saved named condition
keeps its model and class label even when another model is loaded. Waypoint, leg-start, and
percentage rules check the condition once at the selected event. **Anywhere
on the leg** runs once on the first match while that leg is active. With
no camera or area condition, it runs at the beginning of the leg. A missing,
stale, or nonmatching detection leaves the mission on its planned route.

Add **Show message**, **Wait at waypoint**, or a compatible command. The
steps run in the displayed order, then the route continues. For example, at
waypoint 2, show “Starting observation”, wait 10 seconds, then show
“Observation complete”.
Wait steps are available at waypoint arrivals. Use the arrow buttons to reorder
steps. Rules that share a trigger use the order shown in the card list.

For observation at a waypoint or along a leg, add **Mark sighting**, **Capture
image**, or **Loiter here**. Mark sighting records the aircraft
location when the step runs. The latest sighting for the selected aircraft and
run appears on the Fly map. Capture image saves a JPEG from the onboard DigiView
feed. Loiter here settles the aircraft at its current position and holds
for the chosen duration, then continues. Wait and loiter durations accept positive
whole seconds from 1 to 2147483647 (the numeric representation limit, not an
operational timing cap). There is no 60-second step or 300-second mission limit.
Saving a step over 60 seconds or a total over 300 seconds, weighted by repeat
passes, requires the `mission_extended_durations` capability. The same check
applies to reusable behavior saves, mutations, and explicit retries; older
DCLink builds cannot receive these extensions. Live loiter countdowns can include
the additional 10-second settling allowance without overflowing the duration.

Flight status shows the current observation step. **Run history** shows recent
completed observation actions, including the saved JPEG name. Sighting records
and photos are saved onboard under `logs/mission-observations/<run_id>/`. They
remain available after the flight. Use **Cancel run** to stop the run and hand
the aircraft off to Hold. An observation action that fails or times out also
stops the run and hands off to Hold.

Expand **Reusable behaviors** below the steps to save a named sequence or copy
one into the rule. QGC and Maintenance use the same behavior library. Copying
replaces the rule's steps, and you can edit the copy before applying the rule.
Each saved mission revision keeps its own steps when a behavior is removed.

Refresh the DCLink mission library to load compatible command choices. Select
**Custom command**, then choose the advertised command by label and canonical ID.
Only these mission-safe IDs are supported:

| Command ID | Setting | Meaning when supplied | Runtime default when omitted |
| --- | --- | --- | --- |
| `copter/move_forward` | `STEP_M` | Signed distance in metres; negative moves backward. | 5 m |
| `copter/move_up` | `STEP_M` | Distance magnitude in metres (absolute value). | 1 m |
| `copter/move_down` | `STEP_M` | Distance magnitude in metres (absolute value). | 1 m |
| `copter/rotate_left` | `STEP_DEG` | Angle magnitude; shortest heading error. | 20° |
| `copter/rotate_north` | None | Turn to north while holding XY. | North |
| `copter/rotate_heading` | `heading_deg` | Absolute whole heading, 0–359° clockwise from north. | See below. |

The movement/relative-angle descriptors have null lower and upper bounds:
null means no bound, not zero. Values must be finite JSON numbers, not booleans
or numeric strings. No other settings, such as `RATE_HZ` or `DONE_ERR`, are
accepted. The heading can use legacy root `heading_deg` or
`command_settings.heading_deg`, never both heading values. Existing legacy
shapes, explicit empty settings, and absent fields are retained; QGC does not
write runtime defaults into saved steps. A new settings-form heading is required;
an existing command with no heading retains its north (0°) meaning.
Rotate-left guidance uses shortest heading error toward its target, not a
guaranteed left sweep or multiple revolutions.

The **Completion timeout** is a positive whole number of seconds up to
2147483647. Blank omits `timeout_s` and uses the runtime default of 20 seconds.
It is a completion deadline, not the command's run duration. Fly View shows the
remaining command budget without the old fixed 20-second display ceiling.
New command IDs, `command_settings`, or `timeout_s` require
`mission_command_settings` and a valid matching descriptor. The separate
capability member of that name supplies setting types, defaults, nullable bounds,
units, required flags, and timeout metadata; `mission_commands` remains a list
of `{id, label}`. Unavailable or malformed metadata leaves saved fields visible
and unchanged, rather than substituting defaults. Unknown action fields or values
open read-only, with their raw step content visible. The same capability gate
covers behavior saves, normal mutations, and original-request retries.
Plain north and legacy root-heading commands remain compatible with older
`mission_command_steps` backends.

**Cancel run** ends the mission and requests Hold while a command is active.
A command timeout or failure also requests Hold. If a saved step is unavailable
on the connected DCLink, the editor keeps it visible for replacement and
blocks uploading the draft until its command steps are compatible.

**Apply** updates the draft. **Save** commits the mission and its rules
together. Every run uses its selected saved revision. The Fly View status strip
shows the wait countdown and new messages. Open **DCLink Mission** to see the
latest message for that run or use the existing Cancel controls. New drafts
and imported routes use mission format 2. Mission format 1 can be opened read
only and is unavailable for Start.

Rules with a camera condition or along-leg timing require a DCLink build
that supports those features. Existing waypoint and leg-start rules continue
to work on mission-format 2 builds.

### PX4 SITL verification

From the Copilot checkout on `dev-0.8-qgc-missions`, run the interactive
launcher with PX4 v1.18.0 SITL and an executable SynclairQGC build. It isolates
all three processes on loopback and creates a fresh QGC profile and mission
library. It prints the artifacts directory used in the steps below.
[Copilot SITL setup](https://github.com/SynclairVision/Copilot/blob/dev-0.8-qgc-missions/docs/planner.md#px4-sitl-mission-validation)

```bash
bash src/tools/sitl/run_qgc_mission.sh /path/to/px4-sitl /path/to/SynclairQGC
```

1. Wait for the aircraft on the launcher-configured UDP link. In Fly View,
   enable the Synclair overlay and add a profile in **Settings → Network**.
   Set host to `127.0.0.1`, **MAVLink router UDP port** to `14570`, and the
   local **Listen port** to `14571`. Save the profile and choose **Connect**.
   Keep **Use TCP for Video and DigiView Control** clear.
2. In **Plan → DCLink mission**, refresh, create a route with two well-spaced
   waypoints, and set positive above-HOME altitudes and small acceptance radii
   for SITL, such as 8 m altitude and a 4 m radius. Add **Face north → Show
   message** at waypoint 1 and at 50% of the
   leg, then **Save**. Refresh and verify the saved revision. With
   the simulator airborne in Hold, open **Fly View → DCLink Mission**, choose
   that revision, select **Start mission…**, and **Confirm Start**. Start facing
   away from north. The countdown should appear at each trigger and the
   remaining step and route should resume. Use distinct messages to identify
   each trigger. Repeat with **Cancel run** during a turn and verify Hold from
   PX4 telemetry and that the following message is absent.
3. Use a separate mission with a 60-second step to **Wait at waypoint**. Set
   `run` in a terminal to the printed artifacts directory. During the wait,
   run `touch "$run/mission-link-down"`. After a few seconds, expect **Mission
   status unknown · refresh DCLink** and unavailable Cancel. Run
   `rm "$run/mission-link-down"` and choose **Refresh** to recover the original
   run's status. The countdown should continue from where the aircraft is.
4. During another wait, run `touch "$run/restart-qgc"` and confirm the exit
   prompt if it appears. Re-enable the overlay if necessary. Check that QGC
   recovers the library and reports the existing run or its final status. PX4
   can enter its configured failsafe while QGC's joystick and heartbeat are
   absent. On a separate run, use `touch "$run/restart-dclink"`. Verify PX4
   enters Hold on graceful shutdown, then choose **Refresh**. Check the
   aircraft and choose **I checked the aircraft and run status**. Verify the
   saved revision is still available and a new run requires **Confirm Start**.
5. With QGC's seeded virtual joystick active and PX4 configured to accept it,
   start another run. During the wait or turn, close the popup and briefly
   move the lateral stick away from center, then release. PX4 v1.18 uses stick
   movement speed for override. Check `wire.log` for `QGC_STICK` followed by
   the switch from Offboard to Position. Reopen **DCLink Mission** to verify
   the stopped status. [PX4 joystick configuration](https://docs.px4.io/v1.18/en/config/joystick)

## Continue a stopped mission

After an eligible Cancel or pilot takeover, open **DCLink Mission → Continue
mission…** in Fly View once the aircraft is ready. The default **Next pending
waypoint** keeps the saved visit and repeat pass. **Last reached waypoint**
revisits a waypoint in the same part of the route. **Closest remaining waypoint**
can skip ahead within the current pass or non-repeating stretch. Check the
direct path on the map, the waypoint and pass, and any skipped visits before
selecting **Confirm Continue**. The saved revision, aircraft and HOME must
match the stopped run. A DCLink restart requires a fresh Start.

## Repeat waypoint sections

In **Repeat sections**, choose **Add repeat section**, pick the first and last
waypoint, and enter **Total passes**. The first traversal counts as one.
Select **Apply**, then **Save**. The map highlights the range and the
direct return leg from its last waypoint to its first.

For example, set waypoints 5–9 to five total passes. DCLink flies 1–4, then
5–9 five times, then continues with 10–11. Waypoint and forward-leg rules
inside the range are eligible again on every pass. The return leg has no leg
rules. **DCLink Mission** in Fly View shows the range and current pass.
Use **Cancel run** to hand control to Hold during any pass or return leg.

Sections can be adjacent. Give each section its own endpoints and keep the
ranges separate. If an endpoint is removed or moved out of order, edit the
section before saving.

## Behavior areas

In **Areas**, choose **Draw area on map**. Tap at least three corners in order,
name the area, and select **Finish area**. QGC closes the outline when you
finish. Use **Undo corner** to remove the last tap, or use **Edit → Redraw** to
replace an existing outline while keeping its rule assignments. **Save**
publishes the route, rules, and areas together.

Select **No-fly area (all altitudes)** to mark the area's two-dimensional footprint
as forbidden at every altitude. Saved and preview no-fly polygons use warning
styling and a **No-fly** label. Normal areas keep their existing appearance.
Apply, renaming, advisory edits, Redraw, Undo corner, and mission copies retain the
flag. The optional JSON `no_fly` field accepts only a boolean; absent or `false`
means a normal area. Unknown fields or invalid flag values remain read-only.
Saving a document containing this field requires `mission_no_fly_areas`, including
an explicit `false` because older backends reject unknown area fields. A new
normal area omits the field.

Routes that conflict with a no-fly footprint remain saveable for later correction.
DCLink owns Start/Continue admission checks for planned point/leg conflicts.
With a no-fly footprint, horizontal `copter/move_forward` commands (including
negative distances) and native autopilot RTL cannot be checked and prevent
admission. Vertical and rotation commands freeze XY and remain eligible.
This does not add in-flight checking or avoidance.
Area conditions still select a chain at its trigger:
leaving the area after a match does not cancel the remaining steps.

An optional advisory appears in the Fly View **DCLink Mission** popup while
the aircraft is inside the area on an active run. To scope an action to that
area, pick its name under **Area** in the rule editor. When the rule also has a
camera condition, both have to match. Removing an area prompts you to repair
its rule references before the draft can be saved.

Set **Mission settings → Maximum GPS age for area rules** to require a recent
valid GPS fix when checking an area condition. Enter the maximum age in whole
seconds. **0** disables this additional check. When a rule is skipped because
its GPS fix is missing or too old, **Run history** shows the reason.

Try a route that crosses an area from outside to inside and back out. Add an
**Anywhere on the leg** rule scoped to the area, then save and reload the
mission. In PX4 SITL, use the **DCLink Mission** popup to verify that the
advisory appears while inside and the scoped action runs on its first match.

## Review checklist for future implementation

- Switching destinations never reads, uploads or removes the aircraft plan as a
  side effect of a DCLink mission operation.
- Without an autopilot, a valid local route can be authored and saved to a fresh
  mission-capable DCLink service.
- New, duplicate, rename and delete affect the intended mission and service;
  source changes and duplicate names do not change mission identity.
- Reordering points preserves waypoint IDs and any supported references.
- HOME-relative altitude is labelled consistently; unsupported altitude frames
  and `.plan` items are reported before any draft replacement or remote save.
- Disconnect, restart and source changes preserve local drafts without presenting
  cached server data as current.
- Concurrent Maintenance and QGC edits produce a conflict with **Reload** and
  **Make a copy**, preserving both the local draft and the confirmed server state.
- A lost save reply is reconciled without a duplicate mission, implicit start or
  unconditional overwrite.
- Rule and area data is preserved when a document opens read-only. Saves check
  the required capabilities before uploading the draft.
- In the execution phase, save and start are visibly distinct, prerequisites show
  clear reasons, and edits never mutate a running revision.
- Existing map interaction, aircraft planning, flight controls and the DCLink
  target overlay retain their current behavior.
