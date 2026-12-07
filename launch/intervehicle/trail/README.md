# Intervehicle trail

A USV drives a survey line while AUVs trail it underwater, each relaying its position over simulated links to a topside that shows every vehicle on `goby_liaison`'s Map tab. It is a trimmed copy of the [goby3-course](https://github.com/GobySoft/goby3-course) `trail` mission.

```
                 satellite link                     acoustic link
  topside  <------------------------>  usv  <------------------------>  auv0, auv1, ...
  goby_liaison (Map tab)                pHelmIvP: survey line,           pHelmIvP: BHV_Trail on the USV
                                          BHV_AvoidCollision on the ferry
  topside_manager:                      usv_manager:                     auv_manager:
    NavigationReport -> NodeStatus        sends own position,              sends own position,
                                          relays the AUVs' positions       passes the USV's position to
                                          and the ferry's                  the helm via goby_moos_gateway
```

A ferry runs back and forth across the survey area. The USV's AIS receiver hears it (`goby3_example_trail_contact`, on the USV): the trail MOOS plugin passes it to the helm as a `NODE_REPORT`, where `BHV_AvoidCollision` steers the USV to pass at least 100 m from it (`config/usv.bhv`), and `usv_manager` relays it to the topside over the satellite link.

Each vehicle runs `goby_basic_frontseat_simulator` and `goby_frontseat_interface` driven by a MOOS-IvP helm. Positions cross both links as the DCCL `NavigationReport` in `src/intervehicle/trail/nav.proto`; the topside republishes them as `NodeStatus` on `goby::middleware::frontseat::node_status`, which the Map tab reads. Both links are UDP multicast on this machine, with time-division MAC slots standing in for the real link rates.

## Running

Requires MOOS-IvP and the examples built with `-Dbuild_moos=ON`. The Map tab needs a Goby with the Liaison Map tab.

```
cd launch/intervehicle/trail
./all.launch
```

Then open <http://localhost:50000/map>. The AUVs report every few seconds and the USV more often. `CTRL+C` stops everything.

`goby_liaison` keeps each vehicle's track from when it starts (for `history_seconds`, two hours by default), so the page can be opened at any point in the mission, and every browser shows the same tracks.

- The layer control at the map's top right picks the background: GEBCO bathymetry or OpenStreetMap, with NOAA's depths and chart (US waters only) and OpenSeaMap's seamarks as overlays. Add ENC… uploads an S-57 cell (`.000`, or NOAA's `.zip`), such as [US5MA1FJ](https://www.charts.noaa.gov/ENCs/US5MA1FJ.zip) for this area, which is kept in `~/.goby/liaison/enc` and drawn as another overlay. Converting it needs GDAL (`apt install gdal-bin`).
- The ferry is drawn as a ship on its own Contacts layer, which the layer control switches off, with a dashed ring at the closest the USV's helm aims to pass it (`min_util_cpa_dist`, read from `config/usv.bhv`); and the list's Link and Interval columns say how each vehicle's positions arrive: by satellite, or acoustically and relayed by the USV, and how many seconds apart. Both come from this example's own messages (`trail::Contact` and `trail::LinkReport` in `src/intervehicle/trail/topside.proto`) through `MAPPED` sources in `config/trail.pb.cfg.py`, which map Liaison's attributes to their fields. Liaison has no code for either.
- The Mission layer shows the USV's survey line, read from `config/usv.bhv` so the two cannot drift apart, and an op box 300 m outside it; the Grid layer shows a 200 m grid on the datum; and the map's corner shows the cursor's position in x and y as well as latitude and longitude. All three are configured in `config/trail.pb.cfg.py`.
- The Acoustic links layer draws a line from the USV to each AUV, which `topside_manager` publishes as a `goby.middleware.protobuf.map.Feature` with each relayed report. Both ends follow their vehicles, and a line disappears 30 s after its AUV was last heard.
- The Stop survey and Resume survey buttons in the Commands bar above the map, and Return here from right-clicking the map (after a question), command the USV. Each publishes a `trail::Command` on the topside, configured as an `action` in `config/trail.pb.cfg.py`; `topside_manager` sends it over the satellite link, and on the USV `usv_manager` passes it to the MOOS gateway, whose trail plugin sets the helm's `DEPLOY`, `RETURN` and `RETURN_UPDATE` (see `config/usv.bhv`). The AUVs keep trailing the USV wherever it goes.
- Send survey replaces the USV's survey line with a route built on the map: right-click and choose Add to route for each point (up to 12), then click Send survey. Its `action` writes each point into the command with `point` and `$(POINTS)`; the trail plugin sets the helm's `SURVEY_UPDATE`, and `topside_manager` redraws the Mission layer's survey line as it sends the command.
- Each AUV gains a depth gauge once it dives, from the surface at the top to 5000 m at the bottom on a log scale.
- `trail_map_tiles=none ./all.launch` uses no tiles at all, as on a vessel with no internet connection.
- Drag the bar under the map to make it taller, or use Expand (on the map, under the zoom buttons) to fit it to the window or Full screen to fill the screen. `trail_map_fill=1 ./all.launch` starts the map fitted to the window, for a topside display that only shows the map.
- To add an AUV, raise `trail_n_auvs` on every line of `all.launch` and add another `auv.launch` line. The AUVs fan out from abeam to astern of the USV, 150 m off, each 10 m deeper than the last.

Both links are UDP multicast, which reaches other machines on the network, so the ports are derived from the host name: copies on two machines do not hear each other. Set `trail_multicast_port` to choose them (the acoustic link uses the next port).

The simulation runs at 5x real time (`warp` in `config/trail.pb.cfg.py`). Configuration is generated by `config/trail.pb.cfg.py <role> <app>`, which also documents the vehicle and modem ids.

## Smoke test

```
goby test run trail_test.yml
```

Launches the mission and passes when the USV and both AUVs, at their trail depths, reach the topside with link reports for the Map tab's columns, each AUV's acoustic link is drawn, the ferry, heard by the USV's AIS receiver, reaches the topside, the commands the buttons send stop and restart the USV, and a new survey redraws the survey line.

## Map tab checklist

Run with the mission up and a browser on the Map tab. Selectors are the style classes the Map tab sets for this purpose.

| Check | Steps | Pass when |
|---|---|---|
| Tab registers | Click Map in the menu. | The path is `/map` and `.leaflet-container` is visible. |
| Tiles load | Wait for the map to settle. | `img.leaflet-tile-loaded` exists; with `trail_map_tiles=none` there are none and the vehicles still render. |
| Vehicles appear | Wait up to 60 s. | `.map-vehicle` markers and `tr.map-vehicle-row` rows for usv, auv0 and auv1. |
| Motion and heading | Record marker positions and arrow `rotate()`; wait 20 s. | Every marker moved; each rotation matches its row's heading within 2°. |
| Tracks grow | Count points on each track; wait. | Every vehicle's count increased. |
| Click to centre | Click the auv1 row. | The map centre is auv1's reported position (the row's tooltip). |
| Follow | Pick usv in Follow; wait two updates; drag the map. | usv stays within 20 px of the map centre and its row is `.followed`; the drag sets Follow back to None. |
| Fit all | Zoom in three times, click Fit all. | All markers are inside the map. |
| Pause | Click Pause, wait 5 s, click Resume. | No marker moved while paused and the button read Resume; all moved after. |
| Clear tracks | Click Clear (under Tracks); then reload. | Tracks are empty and markers remain, in this browser only; the reload shows the kept tracks again. |
| Open late | Start the mission, wait two minutes, then open the page. | Every vehicle's track already shows those two minutes. |
| Two browsers | Open the page in two browser profiles and compare. | The same vehicles, positions and tracks in both. |
| Trail | Set the Trail slider to 30 s, then to All; stop auv0's manager with Trail at 30 s. | Each track shows only its last 30 s, then everything kept; auv0's trail empties 30 s after its last position. |
| Layers | Open the layer control; pick OpenStreetMap and switch on the seamarks; reload. | Starts on GEBCO with the NOAA chart; tiles come from the chosen servers; the choice is kept after the reload. |
| Contacts | Wait for the ferry; open the layer control and switch Contacts off, then on. | The ferry is a ship heading along its route, listed with X and Y; switching Contacts off hides it and leaves the vehicles; the choice is kept after a reload. |
| Ferry avoidance | Watch the USV as the ferry crosses its survey line (Follow usv, or the Ruler between them). | A dashed 100 m ring follows the ferry; as it closes the USV turns away from its line, and passes with the ferry outside the ring before returning to the survey. |
| Vehicles | Click Vehicles; for auv1 uncheck Shown; for the ferry pick red, choose Diamond and uncheck Trail; close the dialog and reload. | auv1's marker, row, track and acoustic link disappear; the ferry is a red diamond with no track and its ring stays; all of this is kept after the reload; Reset returns each vehicle to its configured style. |
| Age and depth | Wait for the AUVs to dive; click Vehicles, set auv0's Age to Off and the usv's Depth to On; set the depth threshold to 15 m and reload. | Each AUV gains a depth gauge once below 1 m, and its age once it goes 10 s between positions; both stay after it surfaces or reports again. auv0's age goes, the usv gets a 0 m gauge, and the modes and threshold are kept after the reload, when only auv1 (at 20 m) regains a gauge in Auto. |
| Profiles | Pick usv in Follow, set Trail to All and switch the seamarks on; click Save… and save it as survey. In a second browser profile choose survey under Profile, then Default; then Delete. | The second browser follows usv with Trail All, the seamarks and the first browser's vehicle styles; Default returns it to the configured view; after the delete neither browser lists survey. |
| Link columns | Wait for every vehicle to report twice. | Link reads SATELLITE for usv and ACOUSTIC_VIA_USV for the AUVs; Interval is a second or two for usv and longer for each AUV, which waits for its acoustic slot. |
| Mission and grid | Open the layer control; switch Mission off and on. | The dashed op box surrounds the survey line, which the USV follows; the grid's lines are 200 m apart and labelled along its south and west edges; Mission off hides the box and line. |
| Cursor x/y | Hover over a vehicle's marker. | The corner's x and y are within a few metres of that vehicle's X and Y in the list. |
| Acoustic links | Wait for each AUV to report; stop `goby3_example_trail_auv_manager` for auv0 and wait 30 s. | A dashed line runs from the USV to each AUV and follows both as they move; auv0's disappears, and auv1's stays. |
| Stop and resume | Click Stop survey; when the USV has stopped, click Resume survey. | The status beside the buttons reads Sent Stop survey; within a few seconds the USV's speed is 0.0 and the AUVs gather behind it; after Resume survey it runs at 1.5 m/s along the survey line again. |
| Return here | Right-click the map well away from the USV, choose Return here and answer Yes; then click Resume survey. | The menu is titled with the point's latitude and longitude; the USV turns for the point and slows to a stop there; Resume survey takes it back to the survey line. |
| Send survey | Right-click the map three times near the USV, each time choosing Add to route; click Undo point, add it again, then click Send survey and answer Yes. | The route is drawn as numbered points joined by a dashed purple line and the status after Route reads 3 points; the Mission layer's survey line is replaced by the route and the USV turns for it, driving it back and forth. |
| Depth gauge | Wait for the AUVs to dive. | Each AUV has a gauge whose fill matches its depth on the log scale; the USV has none. |
| Add ENC | Click Add ENC… and choose `US5MA1FJ.zip`. | The status reads Added US5MA1FJ; `~/.goby/liaison/enc/US5MA1FJ/geojson` holds its layers; the overlay ENC US5MA1FJ draws depth areas, contours and aids, and ENC soundings its soundings from zoom 15; each switches off without the other, and both are there after a reload. |
| Height | Drag the bar under the map down 200 px; reload. | The map grows with the bar and keeps its new height after the reload; a second browser profile starts at 600 px. |
| Expand | Click Expand (on the map); resize the window; click it again. | The map fills the window below the controls and follows the resize, with Expand shown pressed; clicking it again returns to the dragged height. With `trail_map_fill=1` the map starts expanded. |
| Full screen | Click Full screen (on the map); press Esc. | The map and its controls fill the screen and the bar is hidden; Esc returns to the dragged height. |
| Tab switching | Open Scope for 15 s, return to Map. | Tracks include the points received while away; no console errors. |
| Stale | Stop `goby3_example_trail_auv_manager` for auv0; wait 30 s. | auv0's marker and row are `.stale` with a growing age; the others are not; Fit all leaves auv0 out. |
| Second session | Open the page in a second browser profile, then close it. | The first page keeps updating, and the second showed the tracks from before it opened. |
| Visual | Screenshot each tile variant. | Arrows point along the tracks, labels are legible at the default zoom, and nothing overflows the page. |
