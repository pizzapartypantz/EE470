#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecureBearSSL.h>
#include <HX711.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// -------------------- USER SETTINGS --------------------
const char* WIFI_SSID = "Iphone (6)";
const char* WIFI_PASSWORD = "oogabooga69";

const char* EVENT_URL = "https://jasondowning.com/feeding_insert.php";

// -------------------- GPIO ASSIGNMENTS --------------------
const int HX711_DOUT = D5;
const int HX711_SCK = D6;
const int IR_OUT = D7;
const int IR_EN = D0;
const int OLED_SDA = D2;
const int OLED_SCL = D1;
const int REFILL_BUTTON = D3;
const int SYSTEM_BUTTON = D4;
const int RED_LED = D8;

// -------------------- CONFIGURATION --------------------
const float CALIBRATION_FACTOR = 221.9007;
const float EMPTY_THRESHOLD = 10.0;
const float EMPTY_HYSTERESIS = 2.0;
const float MIN_CONSUMPTION = 1.0;

const int SAMPLE_COUNT = 20;
const int SAMPLE_DELAY = 50;
const int MIN_DETECTIONS = 1;
const int IR_PULSE_US = 600;

const unsigned long SESSION_TIMEOUT = 5000;
const unsigned long OLED_INTERVAL = 500;
const unsigned long BUTTON_DEBOUNCE = 50;
const unsigned long WIFI_RETRY_INTERVAL = 10000;

// Maximum number of events stored while Wi-Fi is unavailable
const int MAX_PENDING_EVENTS = 10;

// -------------------- OBJECTS --------------------
HX711 scale;
Adafruit_SSD1306 display(128, 64, &Wire, -1);

// -------------------- WEIGHT VARIABLES --------------------
float current_weight = 0;
float stable_weight = 0;
float starting_weight = 0;

float weight_buffer[10];
int weight_index = 0;
int weight_count = 0;

// -------------------- IR VARIABLES --------------------
bool presence = false;
int ir_samples = 0;
int ir_detections = 0;
int last_detection_count = 0;
unsigned long last_ir_sample = 0;

// -------------------- SESSION VARIABLES --------------------
bool session_active = false;
unsigned long session_start = 0;
unsigned long last_presence = 0;

// -------------------- REFILL BUTTON VARIABLES --------------------
bool previous_button = HIGH;
bool stable_button = HIGH;
unsigned long button_changed = 0;

bool refill_pending = false;
unsigned long refill_requested = 0;

// -------------------- SYSTEM BUTTON VARIABLES --------------------
bool system_enabled = true;

bool previous_system_button = HIGH;
bool stable_system_button = HIGH;
unsigned long system_button_changed = 0;

// -------------------- DISPLAY/WIFI VARIABLES --------------------
bool oled_ready = false;
bool bowl_empty = false;

String last_event = "READY";

unsigned long last_display = 0;
unsigned long last_wifi_attempt = 0;

// -------------------- PENDING EVENT STORAGE --------------------
struct PendingEvent {
    int duration;
    float ate;
    int code;
};

PendingEvent pending_events[MAX_PENDING_EVENTS];
int pending_event_count = 0;

// -------------------- WIFI --------------------
void check_wifi() {
    if (WiFi.status() == WL_CONNECTED) {
        return;
    }

    unsigned long now = millis();

    if (now - last_wifi_attempt < WIFI_RETRY_INTERVAL &&
        last_wifi_attempt != 0) {
        return;
    }

    last_wifi_attempt = now;

    Serial.print("Connecting to Wi-Fi: ");
    Serial.println(WIFI_SSID);

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    unsigned long start = millis();

    while (WiFi.status() != WL_CONNECTED &&
           millis() - start < 10000) {

        delay(250);
        Serial.print(".");
        yield();
    }

    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        Serial.print("Wi-Fi connected. ESP IP: ");
        Serial.println(WiFi.localIP());

        Serial.print("RSSI: ");
        Serial.println(WiFi.RSSI());
    } else {
        Serial.println("Wi-Fi connection failed.");
    }
}

// -------------------- STORE EVENT --------------------
void store_pending_event(int duration, float ate, int code) {
    if (pending_event_count >= MAX_PENDING_EVENTS) {
        Serial.println("Pending event storage is full.");
        Serial.println("Event could not be stored.");
        return;
    }

    pending_events[pending_event_count].duration = duration;
    pending_events[pending_event_count].ate = ate;
    pending_events[pending_event_count].code = code;

    pending_event_count++;

    Serial.print("Event stored for later transmission. Pending events: ");
    Serial.println(pending_event_count);
}

// -------------------- SEND ONE EVENT --------------------
bool transmit_event(int duration, float ate, int code) {
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }

    String url = String(EVENT_URL) +
                 "?duration=" + String(duration) +
                 "&ate=" + String(ate, 2) +
                 "&code=" + String(code);

    BearSSL::WiFiClientSecure client;
    client.setInsecure();

    HTTPClient http;
    http.setTimeout(10000);

    if (!http.begin(client, url)) {
        Serial.println("Could not start HTTPS connection.");
        return false;
    }

    int httpCode = http.GET();

    Serial.print("HTTP status: ");
    Serial.println(httpCode);

    bool success = false;

    if (httpCode >= 200 && httpCode < 300) {
        Serial.println("Server response:");
        Serial.println(http.getString());
        success = true;
    } else {
        Serial.println("Event transmission failed.");

        if (httpCode > 0) {
            Serial.println(http.getString());
        }
    }

    http.end();

    return success;
}

// -------------------- SEND OR STORE EVENT --------------------
void send_record(int duration, float ate, int code) {
    Serial.println("------------------------");

    if (code == -1) {
        Serial.println("Processing REFILL event");
    } else {
        Serial.println("Processing ATE event");
    }

    Serial.print("Duration: ");
    Serial.println(duration);

    Serial.print("ATE: ");
    Serial.println(ate, 2);

    Serial.print("Code: ");
    Serial.println(code);

    // Try reconnecting before storing the event
    check_wifi();

    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("Wi-Fi unavailable.");
        Serial.println("Storing event for later transmission.");

        store_pending_event(duration, ate, code);

        Serial.println("------------------------");
        return;
    }

    // Try sending immediately
    if (transmit_event(duration, ate, code)) {
        Serial.println("Event sent successfully.");
    } else {
        Serial.println("Event failed to send.");
        Serial.println("Storing event for later transmission.");

        store_pending_event(duration, ate, code);
    }

    Serial.println("------------------------");
}

// -------------------- SEND STORED EVENTS --------------------
void send_pending_events() {
    if (pending_event_count == 0) {
        return;
    }

    if (WiFi.status() != WL_CONNECTED) {
        return;
    }

    Serial.print("Attempting to send ");
    Serial.print(pending_event_count);
    Serial.println(" stored event(s).");

    while (pending_event_count > 0 &&
           WiFi.status() == WL_CONNECTED) {

        PendingEvent event = pending_events[0];

        Serial.println("Sending stored event...");

        bool success = transmit_event(
            event.duration,
            event.ate,
            event.code
        );

        if (!success) {
            Serial.println("Stored event was not sent.");
            Serial.println("It will remain queued.");
            break;
        }

        Serial.println("Stored event sent successfully.");

        // Remove the successfully sent event
        for (int i = 0; i < pending_event_count - 1; i++) {
            pending_events[i] = pending_events[i + 1];
        }

        pending_event_count--;

        Serial.print("Remaining stored events: ");
        Serial.println(pending_event_count);

        delay(100);
        yield();
    }
}

// -------------------- WEIGHT READING --------------------
void read_weight() {
    if (!scale.is_ready()) {
        return;
    }

    float reading = scale.get_units(1);

    weight_buffer[weight_index] = reading;
    weight_index = (weight_index + 1) % 10;

    if (weight_count < 10) {
        weight_count++;
    }

    float total = 0;

    for (int i = 0; i < weight_count; i++) {
        total += weight_buffer[i];
    }

    current_weight = total / weight_count;

    if (current_weight < 0) {
        current_weight = 0;
    }
}

// -------------------- IR SENSOR --------------------
bool read_ir_sample() {
    digitalWrite(IR_EN, HIGH);
    delayMicroseconds(IR_PULSE_US);

    bool detected = digitalRead(IR_OUT) == LOW;

    digitalWrite(IR_EN, LOW);

    return detected;
}

void read_presence() {
    unsigned long now = millis();

    if (now - last_ir_sample < SAMPLE_DELAY) {
        return;
    }

    last_ir_sample = now;

    if (read_ir_sample()) {
        ir_detections++;
    }

    ir_samples++;

    if (ir_samples >= SAMPLE_COUNT) {
        presence = ir_detections >= MIN_DETECTIONS;
        last_detection_count = ir_detections;

        ir_samples = 0;
        ir_detections = 0;
    }
}

// -------------------- SYSTEM ON/OFF BUTTON --------------------
void handle_system_button() {
    bool reading = digitalRead(SYSTEM_BUTTON);

    if (reading != previous_system_button) {
        system_button_changed = millis();
    }

    if (millis() - system_button_changed >= BUTTON_DEBOUNCE &&
        reading != stable_system_button) {

        stable_system_button = reading;

        if (stable_system_button == LOW) {
            system_enabled = !system_enabled;

            if (system_enabled) {
                last_event = "SYSTEM ON";
                Serial.println("System turned ON.");
            } else {
                last_event = "SYSTEM OFF";

                session_active = false;
                refill_pending = false;

                digitalWrite(IR_EN, LOW);
                digitalWrite(RED_LED, LOW);

                Serial.println("System turned OFF.");
            }
        }
    }

    previous_system_button = reading;
}

// -------------------- REFILL BUTTON --------------------
void handle_refill() {
    bool reading = digitalRead(REFILL_BUTTON);

    if (reading != previous_button) {
        button_changed = millis();
    }

    if (millis() - button_changed >= BUTTON_DEBOUNCE &&
        reading != stable_button) {

        stable_button = reading;

        if (stable_button == LOW) {
            refill_pending = true;
            refill_requested = millis();
            session_active = false;
            last_event = "REFILLING...";
        }
    }

    previous_button = reading;

    if (refill_pending &&
        millis() - refill_requested >= 2000 &&
        weight_count == 10) {

        refill_pending = false;
        stable_weight = current_weight;
        last_event = "REFILL";

        send_record(-1, current_weight, -1);
    }
}

// -------------------- FEEDING SESSION --------------------
void detect_session() {
    if (refill_pending || weight_count < 10) {
        return;
    }

    unsigned long now = millis();

    if (presence) {
        last_presence = now;

        if (!session_active) {
            session_active = true;
            starting_weight = stable_weight;
            session_start = now;

            Serial.println("Feeding session started.");
        }
    } else if (session_active &&
               now - last_presence >= SESSION_TIMEOUT) {

        session_active = false;

        float consumed = starting_weight - current_weight;

        unsigned long duration =
            (last_presence - session_start) / 1000;

        if (consumed >= MIN_CONSUMPTION) {
            last_event = "ATE " + String(consumed, 1) + " g";

            send_record(
                (int)duration,
                consumed,
                1
            );
        } else {
            Serial.println("No food consumed; no database event sent.");
            last_event = "NO EATING";
        }

        stable_weight = current_weight;
    } else if (!session_active) {
        stable_weight = current_weight;
    }
}

// -------------------- EMPTY BOWL WARNING --------------------
void check_warning() {
    if (weight_count < 10) {
        return;
    }

    if (!bowl_empty &&
        current_weight < EMPTY_THRESHOLD) {
        bowl_empty = true;
    }

    if (bowl_empty &&
        current_weight >= EMPTY_THRESHOLD + EMPTY_HYSTERESIS) {
        bowl_empty = false;
    }

    digitalWrite(RED_LED, bowl_empty ? HIGH : LOW);
}

// -------------------- NORMAL OLED DISPLAY --------------------
void update_oled() {
    if (!oled_ready ||
        millis() - last_display < OLED_INTERVAL) {
        return;
    }

    last_display = millis();

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("SMART PET FEEDER");

    display.drawLine(0, 12, 127, 12, SSD1306_WHITE);

    display.setTextSize(2);
    display.setCursor(0, 19);
    display.print(current_weight, 1);
    display.print(" g");

    display.setTextSize(1);
    display.setCursor(0, 40);
    display.print("Pet: ");
    display.println(presence ? "DETECTED" : "NONE");

    display.setCursor(0, 54);

    if (refill_pending) {
        display.println("REFILLING...");
    } else if (bowl_empty) {
        display.println("NO FOOD");
    } else {
        display.println(last_event);
    }

    display.display();

    Serial.print("Weight: ");
    Serial.print(current_weight, 2);

    Serial.print(" g | IR: ");
    Serial.print(last_detection_count);
    Serial.print("/20 | Session: ");
    Serial.print(session_active ? "ACTIVE" : "IDLE");

    Serial.print(" | Pending events: ");
    Serial.print(pending_event_count);

    Serial.print(" | Event: ");
    Serial.println(last_event);
}

// -------------------- SYSTEM OFF DISPLAY --------------------
void display_system_off() {
    if (!oled_ready ||
        millis() - last_display < OLED_INTERVAL) {
        return;
    }

    last_display = millis();

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("SMART PET FEEDER");

    display.drawLine(0, 12, 127, 12, SSD1306_WHITE);

    display.setTextSize(2);
    display.setCursor(22, 24);
    display.println("SYSTEM");

    display.setCursor(34, 46);
    display.println("OFF");

    display.display();
}

// -------------------- SETUP --------------------
void setup() {
    Serial.begin(115200);

    pinMode(IR_OUT, INPUT_PULLUP);

    pinMode(IR_EN, OUTPUT);
    digitalWrite(IR_EN, LOW);

    pinMode(REFILL_BUTTON, INPUT_PULLUP);
    pinMode(SYSTEM_BUTTON, INPUT_PULLUP);

    pinMode(RED_LED, OUTPUT);
    digitalWrite(RED_LED, LOW);

    Wire.begin(OLED_SDA, OLED_SCL);

    oled_ready = display.begin(
        SSD1306_SWITCHCAPVCC,
        0x3C
    );

    if (oled_ready) {
        display.clearDisplay();
        display.setTextColor(SSD1306_WHITE);
        display.setTextSize(1);
        display.setCursor(0, 0);
        display.println("Taring scale...");
        display.display();
    }

    scale.begin(HX711_DOUT, HX711_SCK);
    scale.set_scale(CALIBRATION_FACTOR);

    delay(2000);

    scale.tare(20);

    check_wifi();

    Serial.println("Smart Pet Feeder Ready!");
    Serial.println("System is ON.");
}

// -------------------- MAIN LOOP --------------------
void loop() {
    // Check the system ON/OFF button at all times
    handle_system_button();

    // Keep the system inactive while OFF
    if (!system_enabled) {
        digitalWrite(IR_EN, LOW);
        digitalWrite(RED_LED, LOW);

        display_system_off();

        yield();
        return;
    }

    // Check Wi-Fi and send any stored events
    check_wifi();
    send_pending_events();

    // Normal system operation
    read_weight();
    read_presence();
    handle_refill();
    detect_session();
    check_warning();
    update_oled();

    yield();
}
