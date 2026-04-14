import socket
import threading
import json
import omni.timeline
import numpy as np
from omni.isaac.core.prims import XFormPrim

TARGET_OBJECT_PATH = "/World/Cube"

# Global variables to store incoming distances
current_x_distance_cm = 0.0
current_y_distance_cm = 0.0

def udp_listener():
    """ Runs in the background and continuously catches incoming UDP packets """
    global current_x_distance_cm
    global current_y_distance_cm
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("0.0.0.0", 5005)) # Listens everywhere on port 5005
    
    print("Isaac Sim is now listening for ESP32 data on port 5005...")
    while True:
        try:
            data, addr = sock.recvfrom(1024)
            decoded = data.decode('utf-8')

            try:
                packet = json.loads(decoded)
                x_cm = packet.get("x_cm")
                z_cm = packet.get("z_cm")

                if x_cm is not None:
                    current_x_distance_cm = float(x_cm)
                if z_cm is not None:
                    current_y_distance_cm = float(z_cm)
            except json.JSONDecodeError:
                # Backward compatibility with old bridge payload (single float)
                current_x_distance_cm = float(decoded)
        except Exception as e:
            pass

# Start the background listener so it doesn't freeze the Isaac UI
thread = threading.Thread(target=udp_listener, daemon=True)
thread.start()

target_prim = XFormPrim(TARGET_OBJECT_PATH)

def physics_step_callback(step_size):
    """ This function runs every single frame of the simulation """
    global current_x_distance_cm
    global current_y_distance_cm
    
    x_meters = current_x_distance_cm / 100.0
    y_meters = current_y_distance_cm / 100.0
    
    target_prim.set_world_pose(position=np.array([x_meters, y_meters, 0]))

stream = omni.timeline.get_timeline_interface().get_timeline_event_stream()
sub = stream.create_subscription_to_pop(physics_step_callback)

print("Script injected successfully. Hit the PLAY button in Isaac Sim!")

''' How to use it in Isaac Sim:
Open Isaac Sim on the Strong PC.
In the top toolbar, click Create -> Shapes -> Cube. (Look at the Stage panel on the right, it should be named /World/Cube).
Open the Script Editor (Window -> Script Editor).
Paste the code above into the prompt area.
Hit Ctrl+Enter (or click Run at the bottom of the editor).
Now, just click the big Play button on the left sidebar toolbar of Isaac Sim.
When you move your hand in front of the real-world ESP32, the virtual cube on your screen will slide back and forth instantly to follow your hand!'''
