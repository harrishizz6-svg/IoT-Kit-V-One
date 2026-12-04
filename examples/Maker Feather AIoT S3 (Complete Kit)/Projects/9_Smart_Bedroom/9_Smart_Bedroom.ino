]/*
  ESP32 publish telemetry data to VOne Cloud (Smart Bedroom)
  Board: Cytron Maker ESP32
*/

#include "VOneMqttClient.h"

// Device IDs (from your V-One Cloud)
const char* Relay     = "a245a291-1fac-4e61-991b-a64d191bf0d0";
const char* LEDLight1 = "e0ee9b1b-2575-4b16-9627-75b153abc9fe";
const char* LEDLight2 = "499ec26b-8d1c-4901-8cb2-65f231f89e89";
const char* LEDLight3 = "087b3d51-eef2-4b85-a8ee-89898d37a9d0";

// Pins
const int relayPin     = 14;
const int ledPin1      = 32;
const int ledPin2      = 33;   // moved from 35 (input only)
const int ledPin3      = 25;   // moved from 34 (input only)
const int buttonOnPin  = 4;    // Onboard user button -> toggles relay ON / OFF
const int buttonOffPin = 27;   // Extra push button (GPIO27 to GND) -> turns relay OFF

volatile bool relayState = false;
VOneMqttClient voneClient;

// Set by the button task, sent to V-One from loop() so the dashboard stays in sync
volatile bool relayStatusPending = false;
String relayKey = "Relay";     // JSON key V-One uses for the relay (updated from incoming commands)

// For an active-LOW 5V relay driven by the 3.3V ESP32:
// ON  = pull the pin LOW
// OFF = release the pin (input mode), because 3.3V HIGH may not switch it off
void setRelay(bool on) {
  relayState = on;
  if (on) {
    pinMode(relayPin, OUTPUT);
    digitalWrite(relayPin, LOW);
  } else {
    pinMode(relayPin, INPUT);
  }
  Serial.println(on ? "Relay ON" : "Relay OFF");
}

void setLed(int pin, bool on) {
  digitalWrite(pin, on ? HIGH : LOW);
  Serial.println(on ? "LED ON" : "LED OFF");
}

// Turns the relay and all 3 LEDs on or off together
void setAll(bool on) {
  setRelay(on);
  setLed(ledPin1, on);
  setLed(ledPin2, on);
  setLed(ledPin3, on);
}

// Lights each LED for 1 second at startup, to check the wiring
void testLeds() {
  const int pins[3] = { ledPin1, ledPin2, ledPin3 };

  for (int i = 0; i < 3; i++) {
    Serial.print("Testing LED on pin ");
    Serial.println(pins[i]);
    digitalWrite(pins[i], HIGH);
    delay(1000);
    digitalWrite(pins[i], LOW);
  }
}

// Runs separately, so the buttons still work while WiFi or V-One is connecting
// Onboard button -> relay ON / OFF (each press switches it)
// OFF button     -> relay OFF
void buttonTask(void* parameter) {
  const int pins[2] = { buttonOnPin, buttonOffPin };
  int buttonState[2] = { HIGH, HIGH };
  int lastReading[2] = { HIGH, HIGH };
  unsigned long lastChangeTime[2] = { 0, 0 };

  for (;;) {
    for (int i = 0; i < 2; i++) {
      int reading = digitalRead(pins[i]);

      if (reading != lastReading[i]) {
        lastChangeTime[i] = millis();
        lastReading[i] = reading;
      }

      // Debounce: accept the change only after it is stable for 40 ms
      if (millis() - lastChangeTime[i] > 40 && reading != buttonState[i]) {
        buttonState[i] = reading;

        if (buttonState[i] == LOW) {   // pressed
          if (i == 0) {
            Serial.println("Onboard button pressed");
            setRelay(!relayState);
          } else {
            Serial.println("OFF button pressed");
            setRelay(false);
          }
          relayStatusPending = true;   // tell V-One in loop()
        }
      }
    }

    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void setup_wifi() {
  Serial.println();
  Serial.print("Connecting to ");
  Serial.println(WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println();
  Serial.println("WiFi connected");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
}

// Reads ON/OFF from a V-One value, whatever widget sent it:
// switch -> true/false, slider -> number (0 = OFF, anything else = ON), text -> "on"/"true"/"1"
bool valueToOnOff(JSONVar value) {
  String type = JSON.typeof(value);

  if (type == "boolean") {
    return (bool)value;
  }
  if (type == "number") {
    return (double)value != 0;
  }
  if (type == "string") {
    String s = (const char*)value;
    s.trim();
    s.toLowerCase();
    return (s == "true" || s == "on" || s == "1" || (s.toFloat() != 0));
  }
  return false;
}

void triggerActuator_callback(const char* actuatorDeviceId, const char* actuatorCommand) {
  Serial.print("Main received callback : ");
  Serial.print(actuatorDeviceId);
  Serial.print(" : ");
  Serial.println(actuatorCommand);

  JSONVar commandObject = JSON.parse(actuatorCommand);
  JSONVar keys = commandObject.keys();

  if (keys.length() == 0) {
    Serial.println("Empty or invalid command");
    return;
  }

  bool turnOn = false;
  for (int i = 0; i < keys.length(); i++) {
    turnOn = valueToOnOff(commandObject[keys[i]]);
  }

  String id = String(actuatorDeviceId);

  if (id == Relay) {
    relayKey = (const char*)keys[keys.length() - 1];   // remember the key V-One uses
    setRelay(turnOn);
  } else if (id == LEDLight1) {
    setLed(ledPin1, turnOn);
  } else if (id == LEDLight2) {
    setLed(ledPin2, turnOn);
  } else if (id == LEDLight3) {
    setLed(ledPin3, turnOn);
  } else {
    Serial.println("Unknown device ID");
    return;
  }

  voneClient.publishActuatorStatusEvent(actuatorDeviceId, actuatorCommand, true);
}

// Sends the relay's current state to V-One (after a button press)
void publishRelayStatus() {
  String status = "{\"" + relayKey + "\":" + (relayState ? "true" : "false") + "}";
  Serial.print("Sending relay status to V-One: ");
  Serial.println(status);
  voneClient.publishActuatorStatusEvent(Relay, status.c_str(), true);
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  setRelay(false);

  pinMode(ledPin1, OUTPUT);
  pinMode(ledPin2, OUTPUT);
  pinMode(ledPin3, OUTPUT);
  pinMode(buttonOnPin, INPUT_PULLUP);
  pinMode(buttonOffPin, INPUT_PULLUP);

  testLeds();

  // Start the buttons before WiFi
  xTaskCreate(buttonTask, "button", 4096, NULL, 1, NULL);

  setup_wifi();
  voneClient.setup();
  voneClient.registerActuatorCallback(triggerActuator_callback);
}

void loop() {
  if (!voneClient.connected()) {
    voneClient.reconnect();
  }
  voneClient.loop();

  if (relayStatusPending && voneClient.connected()) {
    relayStatusPending = false;
    publishRelayStatus();
  }

  delay(10);
}
