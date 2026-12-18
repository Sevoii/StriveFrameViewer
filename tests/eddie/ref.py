# Run Eddienput's own parser and press/release logic (eddiecontroller.py) on a playbacks file, P1 side, taking the
# first option of every mixup; print one facing-relative RECFLG per frame.
import sys, types, os
HERE = os.path.dirname(os.path.abspath(__file__)); ARG = os.path.abspath(sys.argv[1])
for name in ['PyQt6', 'PyQt6.QtCore', 'eddienput.clock', 'eddienput.vcontroller', 'eddienput.key_emulation', 'eddienput.recording', 'winsound']:
    m = types.ModuleType(name); sys.modules[name] = m
sys.modules['PyQt6.QtCore'].QThreadPool = object
class Clock:
    def __init__(self, fps): pass
sys.modules['eddienput.clock'].Clock = Clock
class State:
    def reset(self): pass
sys.modules['eddienput.vcontroller'].State = State
EDDIE = os.environ['EDDIENPUT_DIR']  # a clone of github.com/nirgoren/Eddienput
sys.path.insert(0, EDDIE)
import eddienput.eddiecontroller as ec
class W:
    def write(self, s): sys.stderr.write(s)
    def flush(self): pass
    def set_color(self, c): pass
ec.writer = W()
ec.direction_map_index = 0
os.chdir(os.path.join(EDDIE, 'eddienput'))
ec.playbacks_file = ARG
assert ec.load_playbacks(), 'load failed'
ec.buttons_queue = []
ec.to_release = set()
for part in ec.sequences:
    ec.process_playback(part[0])
bits = {'BtnX': 0x10, 'BtnA': 0x20, 'BtnY': 0x40, 'BtnB': 0x80, 'BtnShoulderR': 0x100, 'TriggerL': 0x400, 'BtnShoulderL': 0x800}
state = {}
for frame in ec.buttons_queue:
    for b, v in frame:
        state[b] = v
    out = state.get('Dpad', 0)
    for b, bit in bits.items():
        if state.get(b, 0): out |= bit
    print(hex(out))
