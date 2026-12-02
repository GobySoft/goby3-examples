#!/usr/bin/env python3

# Prints the configuration for one application of the intervehicle trail mission.
# Usage: trail.pb.cfg.py {topside|usv|auv} app_name
# Environment: trail_n_auvs (usv, auv), trail_auv_index (auv only), trail_map_tiles and
# trail_map_fill (topside), trail_multicast_port (all)

import os
import re
import socket
import sys
import zlib
from string import Template

def fail(message):
    sys.exit('trail configuration: ' + message)

if len(sys.argv) != 3:
    fail('usage: trail.pb.cfg.py {topside|usv|auv} app_name')
role, app = sys.argv[1:]

config_dir = os.path.dirname(os.path.realpath(__file__))
examples_lib_dir = os.path.normpath(config_dir + '/../../../../build/lib')

# Buzzard's Bay, where the OpenSeaMap overlay has plenty of buoys and lights to show
lat_origin, lon_origin = 41.592344, -70.711260
warp = 5 # must match MOOSTimeWarp

def env_int(name):
    try:
        return int(os.environ[name])
    except (KeyError, ValueError):
        fail('set the {} environment variable (see all.launch)'.format(name))

n_auvs = env_int('trail_n_auvs') if role != 'topside' else 0
auv_index = env_int('trail_auv_index') if role == 'auv' else None

# Vehicle ids: topside 0, USV 1, AUVs from 2. Modem ids are vehicle id + 1 (0 is broadcast),
# with the satellite link on subnet 0x0000 and the acoustic link on subnet 0x0100.
usv_id = 1
vehicle_id = {'topside': 0, 'usv': usv_id, 'auv': 2 + (auv_index or 0)}[role]
platform = 'auv{}'.format(auv_index) if role == 'auv' else role

# Multicast crosses the local network, so copies of this example on two machines would hear each
# other's vehicles. The ports come from the host name instead: the same for every vehicle here,
# different on the next machine. The acoustic link uses the port after the satellite one.
multicast_port = int(os.environ.get('trail_multicast_port',
                                    54500 + 2 * (zlib.crc32(socket.gethostname().encode()) % 500)))

def satellite_modem_id(vid): return vid + 1
def acomms_modem_id(vid): return 0x100 + vid + 1
auv_modem_ids = [acomms_modem_id(2 + i) for i in range(n_auvs)]

app_block = Template('''app {
  name: "$app"
  glog_config { tty_verbosity: QUIET }
  simulation { time { use_sim_time: true warp_factor: $warp reference_microtime: 0 } }
  geodesy { lat_origin: $lat lon_origin: $lon }
}
interprocess { platform: "$platform" }
''').substitute(app=app, warp=warp, lat=lat_origin, lon=lon_origin, platform=platform)

def link(modem_id, port, slots):
    return Template('''  link {
    modem_id: $modem_id
    subnet_mask: 0xFF00
    driver {
      driver_type: DRIVER_UDP_MULTICAST
      [goby.acomms.udp_multicast.protobuf.config] {
        multicast_address: "239.142.0.2"
        multicast_port: $port
        max_frame_size: 1400
      }
    }
    mac { type: MAC_FIXED_DECENTRALIZED $slots }
  }
''').substitute(modem_id=modem_id, port=port, slots=slots)

def satellite_link():
    slots = ' '.join('slot {{ src: {} slot_seconds: 1 max_frame_bytes: 128 }}'.format(
        satellite_modem_id(v)) for v in (0, usv_id))
    return link(satellite_modem_id(vehicle_id), multicast_port, slots)

def acomms_link():
    # the USV gets a slot before each AUV's so it is heard as often as all the AUVs together
    slots = ' '.join('slot {{ src: {} slot_seconds: 10 max_frame_bytes: 128 }} '
                     'slot {{ src: {} slot_seconds: 10 max_frame_bytes: 128 }}'.format(
                         acomms_modem_id(usv_id), auv) for auv in auv_modem_ids)
    return link(acomms_modem_id(vehicle_id), multicast_port + 1, slots)

def gobyd():
    links = {'topside': [satellite_link()],
             'usv': [satellite_link(), acomms_link()],
             'auv': [acomms_link()]}[role]
    return app_block + 'intervehicle {\n' + ''.join(links) + '}\n'

def simulator_port(): return 55000 + vehicle_id
def moos_port(): return 9000 + vehicle_id

def frontseat():
    return app_block + Template('''frontseat_cfg {
  require_helm: true
  helm_running_timeout: 10
  frontseat_connected_timeout: 10
  status_period: 5
  exit_on_error: false
  type: $type
  [goby.middleware.frontseat.protobuf.basic_simulator_config] {
    tcp_address: "127.0.0.1"
    tcp_port: $sim_port
    start {
      lat: $lat
      lon: $lon
      duration: 0
      control_freq: 1
      vehicle { accel: 1.0 hdg_rate: 80 z_rate: 2 }
    }
  }
}
[goby.moos.protobuf.moos_helm] {
  server: "127.0.0.1"
  port: $moos_port
  use_binary_protobuf: false
  moos_parser_technique: TECHNIQUE_PREFIXED_PROTOBUF_TEXT_FORMAT
}
''').substitute(type=role.upper(), sim_port=simulator_port(), moos_port=moos_port(),
                lat=lat_origin, lon=lon_origin)

# trail_map_tiles=none draws no map tiles, as on a vessel with no internet connection; unset uses
# Liaison's layers (GEBCO and OpenStreetMap bases, NOAA chart and OpenSeaMap seamark overlays)
map_tiles = {'': '', 'none': '  blank_background: true\n'}

def survey_line():
    """The USV's survey line, from usv.bhv itself, as x/y points on the datum"""
    text = open(config_dir + '/usv.bhv').read()
    points = re.search(r'polygon\s*=\s*([-\d.,:]+)', text).group(1).split(':')
    return [tuple(float(v) for v in p.split(',')) for p in points]

def ferry_cpa():
    """The closest the USV's helm aims to pass the ferry, from usv.bhv itself"""
    text = open(config_dir + '/usv.bhv').read()
    return float(re.search(r'min_util_cpa_dist\s*=\s*([\d.]+)', text).group(1))

def mission_features():
    """The survey line and an op box 300 m outside it, for the Map tab's Mission layer"""
    line = survey_line()
    margin = 300
    west, east = min(x for x, _ in line) - margin, max(x for x, _ in line) + margin
    south, north = min(y for _, y in line) - margin, max(y for _, y in line) + margin
    point = lambda x, y: 'point {{ x: {:g} y: {:g} }}'.format(x, y)
    box = ' '.join(point(x, y) for x, y in ((west, south), (east, south), (east, north), (west, north)))
    return Template('''  feature {
    id: "opbox" label: "Op box" layer: "Mission"
    style { stroke: "#b7322c" stroke_width: 2 dashed: true fill_opacity: 0.03 }
    part { path { closed: true $box } }
  }
  feature {
    id: "survey" label: "Survey line" layer: "Mission"
    style { stroke: "#e36034" stroke_width: 1.5 opacity: 0.7 }
    part { path { $line } }
  }
  feature {
    id: "ferry_cpa" label: "Ferry CPA" layer: "Contacts"
    style { stroke: "#7a5c00" stroke_width: 1.5 dashed: true fill_opacity: 0.05 }
    part { circle { center { relative_to: "ferry" } radius: $cpa } }
  }
  grid { spacing: 200 extent: 1800 }
''').substitute(box=box, line=' '.join(point(x, y) for x, y in line), cpa='{:g}'.format(ferry_cpa()))

def actions():
    """Buttons and a map menu entry that command the USV, through topside_manager; Send survey
    sends the route built by right-clicking the map (Add to route)"""
    def command(value, point=''):
        return ('publish { group: "trail::command" type: "goby3_examples.trail.Command" '
                'value: "' + value + '"' + (' point: "' + point + '"' if point else '') + ' }')
    return ('  action { label: "Stop survey" ' + command('kind: STOP_SURVEY') + ' }\n'
            '  action { label: "Resume survey" ' + command('kind: RESUME_SURVEY') + ' }\n'
            '  action { label: "Send survey" confirm: true ' +
            command('kind: NEW_SURVEY $(POINTS)', 'survey_point { x: $(XPOS) y: $(YPOS) }') + ' }\n'
            '  action { label: "Return here" where: MAP_MENU confirm: true ' +
            command('kind: RETURN return_x: $(XPOS) return_y: $(YPOS)') + ' }\n')

def liaison():
    tiles = os.environ.get('trail_map_tiles', '')
    if tiles not in map_tiles:
        fail('trail_map_tiles, when set, must be none')
    # trail_map_fill=1 starts the map fitted to the window, for a display that only shows the map
    fill = '  map_fill_window: true\n' if os.environ.get('trail_map_fill') == '1' else ''
    # The vehicles come from NodeStatus; the ferry and the link columns come from the example's own
    # messages through MAPPED sources, with no code in Liaison for either
    return app_block + Template('''http_address: "0.0.0.0"
http_port: 50000
load_shared_library: "$lib"
pb_map_config {
  stale_timeout_seconds: 30
$tiles$fill$features  source { kind: NODE_STATUS }
$actions  source {
    kind: MAPPED
    type: "goby3_examples.trail.Contact"
    group_regex: "^trail::contact$$"
    layer: "Contacts"
    default_type: SHIP
    field { attribute: "name" path: "name" }
    field { attribute: "x" path: "x" }
    field { attribute: "y" path: "y" }
    field { attribute: "heading" path: "course" }
    field { attribute: "speed" path: "speed" }
  }
  source {
    kind: MAPPED
    type: "goby3_examples.trail.LinkReport"
    group_regex: "^trail::link$$"
    field { attribute: "name" path: "name" }
    field { attribute: "link" header: "Link" path: "link" }
    field { attribute: "interval" header: "Interval (s)" path: "interval" }
  }
}
''').substitute(lib=examples_lib_dir + '/libgoby3_example_trail_messages.so', tiles=map_tiles[tiles],
                fill=fill, features=mission_features(), actions=actions())

def contact():
    return app_block

def manager():
    if role == 'topside':
        return app_block + 'usv_modem_id: {}\n'.format(satellite_modem_id(usv_id))
    if role == 'usv':
        return app_block + 'vehicle_id: {}\ntopside_modem_id: {}\n'.format(
            vehicle_id, satellite_modem_id(0)) + ''.join(
            'auv_modem_id: {}\n'.format(m) for m in auv_modem_ids)
    return app_block + 'vehicle_id: {}\nusv_modem_id: {}\n'.format(
        vehicle_id, acomms_modem_id(usv_id))

def moos_gateway():
    return app_block + 'moos {{ server: "localhost" port: {} }}\npoll_frequency: 10\n'.format(
        moos_port())

def moos():
    return Template(open(config_dir + '/vehicle.moos.in').read()).substitute(
        moos_port=moos_port(), community=platform, warp=warp, lat=lat_origin, lon=lon_origin,
        bhv_file='/tmp/goby3_example_trail/{}.bhv'.format(platform),
        speed_max=4 if role == 'auv' else 2)

def bhv():
    if role == 'usv':
        return open(config_dir + '/usv.bhv').read()
    # fan the AUVs out behind the USV from 90 to 270 degrees, each 10 m deeper than the last
    trail_angle = 180 if n_auvs == 1 else 90 + 180 * auv_index // (n_auvs - 1)
    return Template(open(config_dir + '/auv.bhv.in').read()).substitute(
        trail_angle=trail_angle, deploy_depth=10 + 10 * auv_index)

generators = {
    'gobyd': gobyd,
    'goby_frontseat_interface': frontseat,
    'goby_liaison': liaison,
    'goby3_example_trail_topside_manager': manager,
    'goby3_example_trail_usv_manager': manager,
    'goby3_example_trail_auv_manager': manager,
    'goby3_example_trail_contact': contact,
    'goby_moos_gateway': moos_gateway,
    'moos': moos,
    'bhv': bhv,
    'simulator_port': lambda: str(simulator_port()),
}
if app not in generators:
    fail('no configuration for ' + app)
print(generators[app]())
