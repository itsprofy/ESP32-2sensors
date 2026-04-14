import asyncio #source venv/bin/activate
import websockets
import json
import logging
import socket

# Set up basic logging
logging.basicConfig(level=logging.INFO, format='%(asctime)s - %(message)s', datefmt='%H:%M:%S')

class SensorBridge:
    """
    Acts as a middle-layer between the ESP32 hardware and future downstream 
    applications (like Isaac Sim, ROS, or visualization tools).
    """
    def __init__(self, ip_addresses, port=81, isaac_ip="127.0.0.1", isaac_port=5005):
        if isinstance(ip_addresses, str):
            self.ips = [ip_addresses]
        else:
            self.ips = ip_addresses
        self.port = port

        # UDP setup for sending data locally or across the network to Isaac Sim
        self.isaac_ip = isaac_ip
        self.isaac_port = isaac_port
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        logging.info(f"Configured to stream UDP data to Isaac Sim at {self.isaac_ip}:{self.isaac_port}")
        
    async def try_connect(self, uri):
        """Attempts a single connection to a specific URI with a strict timeout."""
        try:
            logging.info(f"Looking for ESP32 at {uri}...")
            # Use asyncio.wait_for so we instantly move to the next IP if it's dead
            async with await asyncio.wait_for(websockets.connect(uri), timeout=2.0) as websocket:
                logging.info(f"✅ Successfully connected to ESP32 at {uri}!")
                await self.receive_loop(websocket)
        except asyncio.TimeoutError:
            logging.debug(f"Timeout connecting to {uri} (ESP32 might be on the other network).")
        except Exception as e:
            logging.debug(f"Failed to connect to {uri}: {e}")
            return False
            
    async def connect(self):
        """Loops through known IP addresses until it finds the ESP32."""
        while True:
            for ip in self.ips:
                uri = f"ws://{ip}:{self.port}/"
                await self.try_connect(uri)
                # If receive_loop exits (connection drops), it will loop to the next IP
            
            logging.error("Could not connect to any known ESP32 IPs. Retrying in 3 seconds...")
            await asyncio.sleep(3)

    async def receive_loop(self, websocket):
        """Continuously listens for incoming data."""
        async for message in websocket:
            try:
                data = json.loads(message)
                self.process_sensor_data(data)
            except json.JSONDecodeError:
                logging.warning(f"Warning: Received invalid JSON -> {message}")
            except Exception as e:
                logging.error(f"Error processing message: {e}")

    def process_sensor_data(self, data):
        """
        Parses the JSON payload and routes the data.
        Keeps the data handling logic totally separate from connection logic.
        """
        if "error" in data:
            # Handle out-of-range or sensor disconnects
            print(f"[Sensor Alert] {data['error']}")
            return

        if "sensor1" in data or "sensor2" in data:
            sensor1 = data.get("sensor1", {})
            sensor2 = data.get("sensor2", {})

            sensor1_filtered = sensor1.get("filtered")
            sensor2_filtered = sensor2.get("filtered")

            s1_txt = f"{sensor1_filtered:>6.1f}" if sensor1_filtered is not None else "   -- "
            s2_txt = f"{sensor2_filtered:>6.1f}" if sensor2_filtered is not None else "   -- "
            print(f"S1 Filtered: {s1_txt} cm   |   S2 Filtered: {s2_txt} cm")

            self.forward_to_isaac(sensor1_filtered, sensor2_filtered)
            return

        raw_val = data.get("raw")
        filtered_val = data.get("filtered")

        if raw_val is not None and filtered_val is not None:
            # 1. Print Real-Time Feed
            print(f"Raw: {raw_val:>6.1f} cm   |   Filtered: {filtered_val:>6.1f} cm")
            
            # 2. Route to Simulation/Downstream
            self.forward_to_isaac(filtered_val, None)

    def forward_to_isaac(self, x_distance_cm, z_distance_cm):
        """
        Sends axis-ready distances directly to Isaac Sim via UDP as JSON.
        """
        try:
            payload = {
                "x_cm": x_distance_cm,
                "z_cm": z_distance_cm,
            }
            message = json.dumps(payload).encode('utf-8')
            self.sock.sendto(message, (self.isaac_ip, self.isaac_port))
        except Exception as e:
            logging.error(f"Failed to send UDP data to Isaac Sim: {e}")


if __name__ == "__main__":
    # ==========================================
    # SET YOUR ESP32'S POSSIBLE IP ADDRESSES HERE
    # ==========================================
    KNOWN_ESP32_IPS = [
        "192.168.4.1",   # If ESP32 makes its own Hotspot (AP Mode)
        "192.168.43.15", # Example: Replace with the actual IP from POCO PHONE hotspot when it connects
    ]

    # ==========================================
    # SET ISAAC SIM PC'S IP ADDRESS HERE
    # ==========================================
    # Use "127.0.0.1" if Isaac Sim is running on the exact same computer as this script
    # Use the PC's actual local IP (e.g., "192.168.x.x") if Isaac is on a different machine
    ISAAC_SIM_IP = "127.0.0.1" 
    ISAAC_UDP_PORT = 5005

    bridge = SensorBridge(KNOWN_ESP32_IPS, isaac_ip=ISAAC_SIM_IP, isaac_port=ISAAC_UDP_PORT)

    try:
        logging.info("Starting Sensor Bridge... Press Ctrl+C to exit.")
        # Start the async event loop
        asyncio.run(bridge.connect())
    except KeyboardInterrupt:
        logging.info("Bridge stopped by user. Goodbye!")
