# Tractor Telemetry Edge Node (VTEN)
ESP32-based tractor telemetry and diagnostic monitoring system using Wokwi, MQTT and Node-RED.
## Project Overview
The tractor telemetry edge node is an embedded diagnostic system designed to simulate and monitor tractor operating conditions. The system provides sensor readings, detects abnormal operating conditions and communicates telemetry data to an external dashboard.
## Technologies Used
* ESP32
* Arduino C++
* Wokwi
* MQTT
* Node-RED
* GitHub
## Monitored Parameters
* Coolant temperature
* Engine RPM
* Battery voltage
## System Features
* Real-time telemetry monitoring
* Automated operating scenarios
* Fault detection and warning generation
* MQTT-based communicaiton
* Interactive Node-RED dashboard
* Fault recovery monitoring
## System Architecture
The ESP32 generates simulated sensor readings and processes them to identify abnormal operating conditions. Data is transmitted through MQTT to Node-RED, where the readings are processed and displayed through gauges, graphs and warning indicators.
## Automated Testing
The simulation progresses through ten operating scenarios:
1. Normal operation
2. Increased engine load
3. Engine overheating
4. Temperature recovery
5. Low battery voltage
6. Battery recovery
7. Engine overspeed
8. Multiple faults
9. System recovery
10. Engine idle
## Repository Structure
* firmware/ --ESP32 source code and Wokwi configuration
* dashboard/ --Node-RED flow configuration
* documentation/ --System design and testing documentation
## Running the Project
1. Open the tractor telemetry simulation on Wokwi
2. Install and launch Node-RED
3. Import the provided flows.json file.
4. Configure the MQTT broker and matching topics.
5. Deploy the Node-RED flow.
6. Start the Wokwi simulation and observe in the Node-RED dashboard.
## Project Status
The current implementation demonstrates automated telemetry generation, fault detection and remote monitoring in a simulated environment.
