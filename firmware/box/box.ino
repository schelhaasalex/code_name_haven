// The box: four slots, a sensor under each, and a Bluetooth radio that tells
// the phones connected to it when a slot fills or empties.
//
// It speaks the Portside dock protocol, version 1 — the same one as the dock
// with a current sensor on each pad — so the app needs one protocol, not two.
// The phone does the rest: each one connected hears the change, and the one
// that just started charging, with this radio right beside it, starts its
// evening (ReclaimKit/Dock/Box.swift has the same ids).
//
// Board: any ESP32 with Bluetooth LE — an ESP32-C3 or ESP32-S3 dev board, a
// Seeed XIAO ESP32-C3/S3. Not an ESP32-S2: it has no Bluetooth.
// Library: NimBLE-Arduino 2.x (checked against 2.5.1). No lights: the box
// has none since 0.7.
//
// docs/DOCK.md has the wiring, and how to flash it.

#include <NimBLEDevice.h>
#include <Wire.h>
#include <Preferences.h>

// The radio has a fixed number of things it can do at once — advertising is
// one, each connected phone is another (6 in all on an ESP32-C3). NimBLE's
// connection limit lives in the library's nimconfig.h, and setting it past
// what the radio has doesn't fail the build: the board crashes on every boot
// with "assert failed: npl_freertos_mutex_pend", and never advertises. So the
// build fails here instead. On a C3 that means 5 at most: five phones in the
// house connected, and one more advertisement for the next.
#if defined(CONFIG_BT_CTRL_BLE_MAX_ACT) && CONFIG_BT_NIMBLE_MAX_CONNECTIONS >= CONFIG_BT_CTRL_BLE_MAX_ACT
#error "CONFIG_BT_NIMBLE_MAX_CONNECTIONS in NimBLE-Arduino's nimconfig.h is more than this chip's radio can hold; on an ESP32-C3 use 5"
#endif

// ---------------------------------------------------------------- wiring
// Each slot is read one of two ways, and a slot can use either.
//
// A digital input. An IR obstacle module (FC-51 and the like) pulls its output
// LOW when something is over it; so does a switch wired to ground. Set
// SLOT_ACTIVE to HIGH for a sensor that does the opposite. GPIO numbers, not
// the board's labels; on a XIAO ESP32-C3, D1–D4 are 3, 4, 5, 6. Not D0
// (GPIO 2), D8 or D9: the chip reads those while it boots, and a phone sitting
// in that slot at power-on could stop it starting. -1: not wired.
//
// Or an INA219 current sensor on the slot's charging cable, at an I2C address
// (0x40 unless its A0/A1 pads are bridged). A phone counts as in when it is
// drawing current — which is also what "was it me" on the phone asks. -1: none.
//
// As wired now (the ESP32-S3 boxes, 2026-11-25): an INA219 on every slot, at
// 0x40, 0x41, 0x44 and 0x45 for slots 1 to 4, with SDA on GPIO 8 and SCL on
// GPIO 9. Send the box `s` over USB to see which answer and what each reads.
const int SLOTS = 4;
const int SLOT_PINS[SLOTS] = {-1, -1, -1, -1};
const int SLOT_ACTIVE = LOW;
const int SLOT_INA219[SLOTS] = {0x40, 0x41, 0x44, 0x45};
const int I2C_SDA = 8, I2C_SCL = 9;

// The INA219's shunt is 0.1 Ω (R100) and reads in steps of 10 µV: 0.1 mA each.
// Measured on the desk: an empty cable reads about 12 mA, with lone spikes to
// 300; a charging iPhone, 800–900. So a slot is read as the average of the
// last second, and it takes 100 mA to come in and under 30 to go out.
const float MA_PER_STEP = 0.1;
const float IN_MA = 100, OUT_MA = 30;
const int AVERAGE_OVER = 10;      // samples, one per 100 ms

// ---------------------------------------------------------------- the protocol, as in Box.swift
// scripts/shape.sh checks these match Box.swift. A box and an app on
// different ids never hear each other, with no error.
#define SERVICE_UUID   "6e400001-b5a3-f393-e0a9-0000706f7274"
#define SLOT_STATE_UUID "6e400010-b5a3-f393-e0a9-0000706f7274"
#define EVENT_UUID     "6e400011-b5a3-f393-e0a9-0000706f7274"
#define COMMAND_UUID   "6e400020-b5a3-f393-e0a9-0000706f7274"
const int PROTOCOL = 1;
// Said in every hello, so the pilot can tell which boxes are on which build.
const char *FIRMWARE = "0.8";

// Slot state bytes. A presence sensor can only say "something is there", and
// a phone drawing current is charging, so every phone in reads as charging.
const uint8_t EMPTY = 0, CHARGING = 1;

// How long a slot has to say the same thing before the phones are told.
// In is quick: a phone being slid in rocks a sensor on and off for a moment.
// Out is slow, because a phone that hasn't moved can still read as gone: a
// multi-port charger cuts every port for a second or two when another phone
// plugs in, and a nearly full phone trickles, dipping under OUT_MA. Told
// "out", every phone in the box counts down, so a blip is never worth it —
// and the five seconds the card promises start after this, not instead of it.
const unsigned long IN_SETTLE_MS = 400;
const unsigned long OUT_SETTLE_MS = 3000;

NimBLECharacteristic *slotStateChar;
NimBLECharacteristic *eventChar;
uint8_t reported = 0;            // what the phones were last told, a bit per slot
unsigned long differsSince[SLOTS];   // when each slot's sensors stopped agreeing with `reported`; 0 while they agree

// Seconds since 1970 at the moment millis() was zero, once a phone has said
// what time it is. Until then, event times are seconds since power-on.
uint32_t epochAtBoot = 0;

// How many times this box has started, kept in flash. A box that restarts on
// its own — a brownout, a crash — looks fine from a phone; the count going up
// between hellos is how anyone finds out.
uint32_t boots = 0;
// A phone told the time a moment ago and should hear hello once it's
// listening: a hello sent in the same breath as the connect can arrive before
// the phone has subscribed, and be lost.
unsigned long helloDue = 0;

// Every phone in the house stays connected, so as each one connects the box
// has to go straight back to advertising for the next.
//
// `override` on every callback, deliberately. NimBLE-Arduino changed these
// signatures between 1.4 and 2.x; without it, a sketch written for the other
// version compiles cleanly and the callbacks are simply never called — a box
// that takes one phone and then goes quiet.
class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *server, NimBLEConnInfo &info) override {
    Serial.printf("phone connected (%d now)\n", server->getConnectedCount());
    NimBLEDevice::startAdvertising();
  }
  void onDisconnect(NimBLEServer *server, NimBLEConnInfo &info, int reason) override {
    Serial.printf("phone left (%d now)\n", server->getConnectedCount());
    NimBLEDevice::startAdvertising();
  }
};

uint32_t now() { return epochAtBoot + millis() / 1000; }

void send(const char *json) {
  eventChar->setValue((const uint8_t *)json, strlen(json));
  eventChar->notify();
  Serial.println(json);
}

// ---------------------------------------------------------------- commands
// The commands are small and fixed, so they're read by looking for their
// fields rather than with a JSON library.

// The number after "key": in json, or -1.
long numberField(const std::string &json, const char *key) {
  std::string k = std::string("\"") + key + "\":";
  size_t at = json.find(k);
  return at == std::string::npos ? -1 : strtol(json.c_str() + at + k.size(), nullptr, 10);
}

// The string after "key":" in json, or "".
std::string stringField(const std::string &json, const char *key) {
  std::string k = std::string("\"") + key + "\":\"";
  size_t at = json.find(k);
  if (at == std::string::npos) return "";
  size_t from = at + k.size(), to = json.find('"', from);
  return to == std::string::npos ? "" : json.substr(from, to - from);
}

void command(const std::string &json) {
  std::string cmd = stringField(json, "cmd");
  if (cmd == "time") {
    long epoch = numberField(json, "epoch");
    if (epoch > 0) epochAtBoot = (uint32_t)epoch - millis() / 1000;
    helloDue = millis() + 1500;
  } else if (cmd == "ping") {
    char out[48];
    snprintf(out, sizeof out, "{\"v\":%d,\"event\":\"pong\"}", PROTOCOL);
    send(out);
  }
}

class CommandCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override {
    command(c->getValue());
  }
};

// ---------------------------------------------------------------- slots

// Slots filled from the USB cable, for testing on a desk with no sensors
// wired: send 1–4 to toggle that slot, 0 to empty them all. A box in a drawer
// has nothing on the other end of its USB, so this never fires there.
//
// And `i`, for the factory: the box says who it is, as `id Portside-XXXXXXXX`,
// so scripts/dock-tags.sh can print that box's own card.
//
// And `s`, for wiring a slot: every device answering on the sensors' wires,
// and what each slot's current sensor reads — so "the box doesn't see my
// phone" is a sensor that isn't there or one that reads nothing, not a guess.
uint8_t pretend = 0;
char name[24];                    // Portside-XXXXXXXX, set once in setup()
void sensors();

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c >= '1' && c < '1' + SLOTS) pretend ^= (1 << (c - '1'));
    else if (c == '0') pretend = 0;
    else if (c == 'i') Serial.printf("id %s\n", name);
    else if (c == 's') sensors();
  }
}

// The INA219's shunt voltage register, as a number of 10 µV steps; 0 if it
// doesn't answer, which reads as an empty slot rather than a stuck one.
int16_t shuntSteps(int address) {
  Wire.beginTransmission(address);
  Wire.write(0x01);
  if (Wire.endTransmission() != 0 || Wire.requestFrom(address, 2) != 2) return 0;
  return (int16_t)((Wire.read() << 8) | Wire.read());
}

float milliamps[SLOTS][AVERAGE_OVER];
int sample = 0;
unsigned long sampledAt = 0;
uint8_t drawing = 0;              // the current sensors' verdict, a bit per slot

void sampleCurrent() {
  if (millis() - sampledAt < 100) return;
  sampledAt = millis();
  sample = (sample + 1) % AVERAGE_OVER;
  for (int i = 0; i < SLOTS; i++) {
    if (SLOT_INA219[i] < 0) continue;
    milliamps[i][sample] = shuntSteps(SLOT_INA219[i]) * MA_PER_STEP;
    float sum = 0;
    for (int j = 0; j < AVERAGE_OVER; j++) sum += milliamps[i][j];
    float average = sum / AVERAGE_OVER;
    if (average >= IN_MA) drawing |= (1 << i);
    else if (average < OUT_MA) drawing &= ~(1 << i);
  }
}

void sensors() {
  Serial.printf("sensors: SDA %d, SCL %d. Answering:", I2C_SDA, I2C_SCL);
  int found = 0;
  for (int address = 0x08; address < 0x78; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", address); found++; }
  }
  Serial.println(found ? "" : " nothing");
  for (int i = 0; i < SLOTS; i++) {
    if (SLOT_INA219[i] < 0) { Serial.printf("slot %d: no sensor set\n", i + 1); continue; }
    Wire.beginTransmission(SLOT_INA219[i]);
    bool there = Wire.endTransmission() == 0;
    float sum = 0;
    for (int j = 0; j < AVERAGE_OVER; j++) sum += milliamps[i][j];
    Serial.printf("slot %d: INA219 at 0x%02X %s, %.0f mA over the last second (in at %.0f), %s\n",
                  i + 1, SLOT_INA219[i], there ? "answers" : "DOES NOT ANSWER",
                  sum / AVERAGE_OVER, IN_MA, (drawing & (1 << i)) ? "a phone" : "empty");
  }
}

uint8_t readSlots() {
  uint8_t bits = pretend | drawing;
  for (int i = 0; i < SLOTS; i++) {
    if (SLOT_PINS[i] >= 0 && digitalRead(SLOT_PINS[i]) == SLOT_ACTIVE) bits |= (1 << i);
  }
  return bits;
}

void publishState() {
  uint8_t state[SLOTS];
  for (int i = 0; i < SLOTS; i++) state[i] = (reported & (1 << i)) ? CHARGING : EMPTY;
  slotStateChar->setValue(state, SLOTS);
}

// Restarts, how long this run has lasted, why it began, and the build.
void hello() {
  char out[128];
  snprintf(out, sizeof out, "{\"v\":%d,\"event\":\"hello\",\"boots\":%lu,\"up\":%lu,\"reset\":%d,\"fw\":\"%s\"}",
           PROTOCOL, (unsigned long)boots, millis() / 1000, (int)esp_reset_reason(), FIRMWARE);
  send(out);
}

void setup() {
  Serial.begin(115200);
  Preferences flash;
  flash.begin("box", false);
  boots = flash.getUInt("boots", 0) + 1;
  flash.putUInt("boots", boots);
  flash.end();
  for (int i = 0; i < SLOTS; i++) if (SLOT_PINS[i] >= 0) pinMode(SLOT_PINS[i], INPUT_PULLUP);
  Wire.begin(I2C_SDA, I2C_SCL);

  NimBLEDevice::init("");
  // Portside-XXXXXXXX, the last four bytes of the radio's address. That is
  // the box's identity: the factory prints it into the box's card (`?b=`),
  // and a phone reading the card pairs with the box of that name rather than
  // the closest one. Four bytes, not two: across a production run, two boxes
  // sharing two bytes is likely; sharing four is not. Phones still find boxes
  // by their service; the name only says which one.
  const uint8_t *mac = NimBLEDevice::getAddress().getVal();
  snprintf(name, sizeof name, "Portside-%02X%02X%02X%02X", mac[3], mac[2], mac[1], mac[0]);
  NimBLEDevice::setDeviceName(name);

  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  NimBLEService *service = server->createService(SERVICE_UUID);
  slotStateChar = service->createCharacteristic(SLOT_STATE_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  eventChar = service->createCharacteristic(EVENT_UUID, NIMBLE_PROPERTY::NOTIFY);
  service->createCharacteristic(COMMAND_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR)
         ->setCallbacks(new CommandCallbacks());

  reported = readSlots();
  publishState();
  // In NimBLE 2.x the server starts its services; advertising would start it
  // anyway, but saying so here keeps the order readable.
  server->start();

  // The service id fills most of an advertisement's 31 bytes, so the name
  // goes in the scan response.
  NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
  advertising->addServiceUUID(SERVICE_UUID);
  NimBLEAdvertisementData response;
  response.setName(name);
  advertising->setScanResponseData(response);
  advertising->start();
  Serial.printf("%s up, slots %02x, start %lu\n", name, reported, (unsigned long)boots);
}

void loop() {
  readSerial();
  if (helloDue && millis() >= helloDue) {
    helloDue = 0;
    hello();
  }
  sampleCurrent();
  uint8_t sensed = readSlots();
  uint8_t changed = 0;
  for (int i = 0; i < SLOTS; i++) {
    uint8_t bit = 1 << i;
    if (!((sensed ^ reported) & bit)) { differsSince[i] = 0; continue; }
    if (!differsSince[i]) differsSince[i] = millis() | 1;  // never 0, which means "agrees"
    if (millis() - differsSince[i] >= ((sensed & bit) ? IN_SETTLE_MS : OUT_SETTLE_MS)) {
      changed |= bit;
      differsSince[i] = 0;
    }
  }
  if (changed) {
    reported ^= changed;
    publishState();
    slotStateChar->notify();
    // One event per slot that changed, after the state they add up to.
    for (int i = 0; i < SLOTS; i++) {
      if (!(changed & (1 << i))) continue;
      char out[96];
      snprintf(out, sizeof out, "{\"v\":%d,\"slot\":%d,\"event\":\"%s\",\"t\":%lu}",
               PROTOCOL, i + 1, (reported & (1 << i)) ? "docked" : "undocked", (unsigned long)now());
      send(out);
    }
  }
  delay(20);
}
