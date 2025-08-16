#include <Arduino.h>
#include <DHT.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <PubSubClient.h>

// Pin definitions
#define DHTPIN 19
#define FIRE_SENSOR_PIN 8
#define CONTROL_PIN 6 // Fire alarm LED
#define LIGHT_SENSOR_PIN 2 // Light sensor
#define LIGHT_CONTROL_PIN 7 // Light control
#define SWITCH1_PIN 10 // Switch 1
#define SWITCH2_PIN 3 // Switch 2
#define LED1_CONTROL_PIN 18 // LED 1
#define LED2_CONTROL_PIN 1 // LED 2

// Wi-Fi and MQTT credentials
const char* ssid = "DAT";
const char* password = "27332003";
const char* mqtt_server = "brokernhom1.cloud.shiftr.io";
const int mqtt_port = 1883;
const char* mqtt_user = "brokernhom1"; // Thay bằng username thực từ shiftr.io
const char* mqtt_password = "rI3yLeGJ1tUUUZ9B";
const char* mqtt_client_id = "brokernhom1";

// MQTT client
WiFiClient espClient;
PubSubClient mqttClient(espClient);

// DHT11 setup
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

// OLED setup
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define SCREEN_ADDRESS 0x7A // I2C address
#define I2C_SDA 4
#define I2C_SCL 5
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// Global variables
static volatile bool led1State = false; // LED1 state
static volatile bool led2State = false; // LED2 state

// Sensor data types
typedef enum {
  SENSOR_DHT11,
  SENSOR_FIRE,
  SENSOR_FIRE_OFF,
  SENSOR_LIGHT_ON,
  SENSOR_LIGHT_OFF,
  SENSOR_SWITCH1_ON,
  SENSOR_SWITCH1_OFF,
  SENSOR_SWITCH2_ON,
  SENSOR_SWITCH2_OFF
} SensorType;

// Sensor data structure
typedef struct {
  SensorType type;
  float temperature;
  float humidity;
} SensorData;

// Control commands
typedef enum {
  LED_ON,
  LED_OFF,
  LIGHT_ON,
  LIGHT_OFF,
  LED1_ON,
  LED1_OFF,
  LED2_ON,
  LED2_OFF
} ControlCommand;

// FreeRTOS resources
QueueHandle_t sensorQueue;
StaticQueue_t sensorQueueStorage;
uint8_t sensorQueueBuffer[3 * sizeof(SensorData)];

QueueHandle_t dhtMailbox;
StaticQueue_t dhtMailboxStorage;
uint8_t dhtMailboxBuffer[1 * sizeof(SensorData)];

QueueHandle_t controlQueue;
StaticQueue_t controlQueueStorage;
uint8_t controlQueueBuffer[2 * sizeof(ControlCommand)];

QueueHandle_t wifiQueue;
StaticQueue_t wifiQueueStorage;
uint8_t wifiQueueBuffer[2 * 64];

QueueSetHandle_t xQueueSet;
SemaphoreHandle_t xOLEDMutex;
SemaphoreHandle_t xFireSemaphore;
SemaphoreHandle_t xLightSemaphore;
SemaphoreHandle_t xSwitch1Semaphore;
SemaphoreHandle_t xSwitch2Semaphore;

TimerHandle_t xSwitch1DebounceTimer;
TimerHandle_t xSwitch2DebounceTimer;
TimerHandle_t xDHT11Timer;

// Static sensor data
static SensorData fireData;
static SensorData lightData;
static SensorData switch1Data;
static SensorData switch2Data;
static char wifiMessage[64];

// Switch states for debouncing
static volatile int lastSwitch1State = LOW;
static volatile int lastSwitch2State = LOW;

// MQTT reconnect function
void reconnectMQTT() {
  while (!mqttClient.connected()) {
    Serial.print("Attempting MQTT connection...");
    if (mqttClient.connect(mqtt_client_id, mqtt_user, mqtt_password)) {
      Serial.println("connected");
      mqttClient.subscribe("home/control");
    } else {
      Serial.print("failed, rc=");
      Serial.print(mqttClient.state());
      Serial.println(" try again in 5 seconds");
      delay(5000);
    }
  }
}

// MQTT callback for incoming messages
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  char message[64];
  if (length >= sizeof(message)) length = sizeof(message) - 1;
  strncpy(message, (char*)payload, length);
  message[length] = '\0';
  Serial.printf("Received on %s: %s\n", topic, message);

  if (strcmp(topic, "home/control") == 0) {
    ControlCommand cmd;
    if (strcmp(message, "LED1_ON") == 0) {
      cmd = LED1_ON;
      xQueueSend(controlQueue, &cmd, 0);
    } else if (strcmp(message, "LED1_OFF") == 0) {
      cmd = LED1_OFF;
      xQueueSend(controlQueue, &cmd, 0);
    } else if (strcmp(message, "LED2_ON") == 0) {
      cmd = LED2_ON;
      xQueueSend(controlQueue, &cmd, 0);
    } else if (strcmp(message, "LED2_OFF") == 0) {
      cmd = LED2_OFF;
      xQueueSend(controlQueue, &cmd, 0);
    }
  }
}

// Switch 1 debounce callback
void switch1DebounceCallback(TimerHandle_t xTimer) {
  int currentState = digitalRead(SWITCH1_PIN);
  if (currentState == HIGH && lastSwitch1State == LOW) {
    led1State = !led1State;
    switch1Data.type = led1State ? SENSOR_SWITCH1_ON : SENSOR_SWITCH1_OFF;
    switch1Data.temperature = 0.0;
    switch1Data.humidity = 0.0;
    xQueueSend(sensorQueue, &switch1Data, 0);
    xSemaphoreGive(xSwitch1Semaphore);
  }
  lastSwitch1State = currentState;
}

// Switch 2 debounce callback
void switch2DebounceCallback(TimerHandle_t xTimer) {
  int currentState = digitalRead(SWITCH2_PIN);
  if (currentState == HIGH && lastSwitch2State == LOW) {
    led2State = !led2State;
    switch2Data.type = led2State ? SENSOR_SWITCH2_ON : SENSOR_SWITCH2_OFF;
    switch2Data.temperature = 0.0;
    switch2Data.humidity = 0.0;
    xQueueSend(sensorQueue, &switch2Data, 0);
    xSemaphoreGive(xSwitch2Semaphore);
  }
  lastSwitch2State = currentState;
}

// DHT11 timer callback (every 5 seconds)
void dht11TimerCallback(TimerHandle_t xTimer) {
  float humidity = dht.readHumidity();
  float temperature = dht.readTemperature();

  if (isnan(humidity) || isnan(temperature)) {
    Serial.println("DHT11 read failed!");
  } else {
    SensorData sensorData = { .type = SENSOR_DHT11, .temperature = temperature, .humidity = humidity };
    if (xQueueOverwrite(dhtMailbox, &sensorData) == pdPASS) {
      snprintf(wifiMessage, sizeof(wifiMessage), "Temp: %.1fC, Hum: %.1f%%", temperature, humidity);
      xQueueSend(wifiQueue, wifiMessage, 0);
    } else {
      Serial.println("DHT11 mailbox overwrite failed!");
    }
  }
}

// Fire sensor ISR
void IRAM_ATTR fire_isr() {
  fireData.type = digitalRead(FIRE_SENSOR_PIN) ? SENSOR_FIRE : SENSOR_FIRE_OFF;
  fireData.temperature = 0.0;
  fireData.humidity = 0.0;
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xQueueSendToFrontFromISR(sensorQueue, &fireData, &xHigherPriorityTaskWoken);
  xSemaphoreGiveFromISR(xFireSemaphore, &xHigherPriorityTaskWoken);
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Light sensor ISR
void IRAM_ATTR light_isr() {
  lightData.type = digitalRead(LIGHT_SENSOR_PIN) ? SENSOR_LIGHT_ON : SENSOR_LIGHT_OFF;
  lightData.temperature = 0.0;
  lightData.humidity = 0.0;
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xQueueSendToFrontFromISR(sensorQueue, &lightData, &xHigherPriorityTaskWoken);
  xSemaphoreGiveFromISR(xLightSemaphore, &xHigherPriorityTaskWoken);
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Switch 1 ISR with debouncing
void IRAM_ATTR switch1_isr() {
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xTimerResetFromISR(xSwitch1DebounceTimer, &xHigherPriorityTaskWoken);
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Switch 2 ISR with debouncing
void IRAM_ATTR switch2_isr() {
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xTimerResetFromISR(xSwitch2DebounceTimer, &xHigherPriorityTaskWoken);
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

// Sensor data processing task
void sensorDataProcessingTask(void *pvParameters) {
  SensorData sensorData;

  while (1) {
    QueueHandle_t activeQueue = (QueueHandle_t)xQueueSelectFromSet(xQueueSet, portMAX_DELAY);

    if (xQueueReceive(activeQueue, &sensorData, 0) == pdPASS) {
      if (xSemaphoreTake(xOLEDMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        display.clearDisplay();
        display.setTextColor(SSD1306_WHITE);

        ControlCommand cmd;

        switch (sensorData.type) {
          case SENSOR_FIRE:
            cmd = LED_ON;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("ALERT: Fire detected!");
            display.setTextSize(2);
            display.setCursor(0, 0);
            display.print("ALERT!");
            display.setCursor(0, 20);
            display.print("Fire detected!");
            snprintf(wifiMessage, sizeof(wifiMessage), "SMOKE DETECTED");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_FIRE_OFF:
            cmd = LED_OFF;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Fire cleared.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Fire cleared.");
            snprintf(wifiMessage, sizeof(wifiMessage), "SMOKE CLEARED");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_LIGHT_ON:
            cmd = LIGHT_ON;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Light ON.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Light: ON");
            snprintf(wifiMessage, sizeof(wifiMessage), "LIGHT ON");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_LIGHT_OFF:
            cmd = LIGHT_OFF;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Light OFF.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Light: OFF");
            snprintf(wifiMessage, sizeof(wifiMessage), "LIGHT OFF");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_DHT11:
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.printf("Temp: %.1f C", sensorData.temperature);
            display.setCursor(0, 10);
            display.printf("Hum: %.1f %%", sensorData.humidity);
            Serial.printf("Temp: %.1fC, Hum: %.1f%%\n", sensorData.temperature, sensorData.humidity);
            break;
          case SENSOR_SWITCH1_ON:
            cmd = LED1_ON;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Switch 1: LED1 ON.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Switch 1: ON");
            snprintf(wifiMessage, sizeof(wifiMessage), "LED1 ON");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_SWITCH1_OFF:
            cmd = LED1_OFF;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Switch 1: LED1 OFF.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Switch 1: OFF");
            snprintf(wifiMessage, sizeof(wifiMessage), "LED1 OFF");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_SWITCH2_ON:
            cmd = LED2_ON;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Switch 2: LED2 ON.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Switch 2: ON");
            snprintf(wifiMessage, sizeof(wifiMessage), "LED2 ON");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
          case SENSOR_SWITCH2_OFF:
            cmd = LED2_OFF;
            xQueueSend(controlQueue, &cmd, 0);
            Serial.println("Switch 2: LED2 OFF.");
            display.setTextSize(1);
            display.setCursor(0, 0);
            display.print("Switch 2: OFF");
            snprintf(wifiMessage, sizeof(wifiMessage), "LED2 OFF");
            xQueueSend(wifiQueue, wifiMessage, 0);
            break;
        }

        display.display();
        xSemaphoreGive(xOLEDMutex);
      }
    }
  }
}

// Control task
void controlTask(void *pvParameters) {
  ControlCommand cmd;

  while (1) {
    if (xQueueReceive(controlQueue, &cmd, portMAX_DELAY)) {
      switch (cmd) {
        case LED_ON:
          digitalWrite(CONTROL_PIN, HIGH);
          Serial.println("Fire LED ON.");
          break;
        case LED_OFF:
          digitalWrite(CONTROL_PIN, LOW);
          Serial.println("Fire LED OFF.");
          break;
        case LIGHT_ON:
          digitalWrite(LIGHT_CONTROL_PIN, HIGH);
          Serial.println("Light control ON.");
          break;
        case LIGHT_OFF:
          digitalWrite(LIGHT_CONTROL_PIN, LOW);
          Serial.println("Light control OFF.");
          break;
        case LED1_ON:
          digitalWrite(LED1_CONTROL_PIN, HIGH);
          Serial.println("LED1 ON.");
          break;
        case LED1_OFF:
          digitalWrite(LED1_CONTROL_PIN, LOW);
          Serial.println("LED1 OFF.");
          break;
        case LED2_ON:
          digitalWrite(LED2_CONTROL_PIN, HIGH);
          Serial.println("LED2 ON.");
          break;
        case LED2_OFF:
          digitalWrite(LED2_CONTROL_PIN, LOW);
          Serial.println("LED2 OFF.");
          break;
      }
    }
  }
}

// Wi-Fi gatekeeper task
void wifiGatekeeperTask(void *pvParameters) {
  char message[64];
  
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    Serial.println("Connecting to Wi-Fi...");
    delay(1000);
  }
  Serial.println("Connected to Wi-Fi");

  mqttClient.setServer(mqtt_server, mqtt_port);
  mqttClient.setCallback(mqttCallback);

  while (1) {
    if (!mqttClient.connected()) {
      reconnectMQTT();
    }
    mqttClient.loop();

    if (xQueueReceive(wifiQueue, message, pdMS_TO_TICKS(10))) {
      mqttClient.publish("home/status", message);
      Serial.printf("Published to home/status: %s\n", message);
    }
  }
}

// Setup function
void setup() {
  Serial.begin(115200);
  dht.begin();

  // Configure pins
  pinMode(FIRE_SENSOR_PIN, INPUT_PULLDOWN);
  pinMode(LIGHT_SENSOR_PIN, INPUT_PULLDOWN);
  pinMode(CONTROL_PIN, OUTPUT);
  pinMode(LIGHT_CONTROL_PIN, OUTPUT);
  pinMode(SWITCH1_PIN, INPUT_PULLDOWN);
  pinMode(SWITCH2_PIN, INPUT_PULLDOWN);
  pinMode(LED1_CONTROL_PIN, OUTPUT);
  pinMode(LED2_CONTROL_PIN, OUTPUT);
  digitalWrite(CONTROL_PIN, LOW);
  digitalWrite(LIGHT_CONTROL_PIN, LOW);
  digitalWrite(LED1_CONTROL_PIN, LOW);
  digitalWrite(LED2_CONTROL_PIN, LOW);

  // Initialize I2C and OLED
  Wire.begin(I2C_SDA, I2C_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
    Serial.println(F("SSD1306 init failed"));
    while (1);
  }

  // Display initial message
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(F("ESP32-C3 Ready"));
  display.display();
  delay(2000);

  // Create FreeRTOS resources
  sensorQueue = xQueueCreateStatic(3, sizeof(SensorData), sensorQueueBuffer, &sensorQueueStorage);
  dhtMailbox = xQueueCreateStatic(1, sizeof(SensorData), dhtMailboxBuffer, &dhtMailboxStorage);
  controlQueue = xQueueCreateStatic(2, sizeof(ControlCommand), controlQueueBuffer, &controlQueueStorage);
  wifiQueue = xQueueCreateStatic(2, 64, wifiQueueBuffer, &wifiQueueStorage);
  xQueueSet = xQueueCreateSet(3 + 1);
  xOLEDMutex = xSemaphoreCreateMutex();
  xFireSemaphore = xSemaphoreCreateBinary();
  xLightSemaphore = xSemaphoreCreateBinary();
  xSwitch1Semaphore = xSemaphoreCreateBinary();
  xSwitch2Semaphore = xSemaphoreCreateBinary();
  xSwitch1DebounceTimer = xTimerCreate("Switch1Debounce", pdMS_TO_TICKS(50), pdFALSE, NULL, switch1DebounceCallback);
  xSwitch2DebounceTimer = xTimerCreate("Switch2Debounce", pdMS_TO_TICKS(50), pdFALSE, NULL, switch2DebounceCallback);
  xDHT11Timer = xTimerCreate("DHT11Timer", pdMS_TO_TICKS(5000), pdTRUE, NULL, dht11TimerCallback);

  // Check resource creation
  if (!sensorQueue || !dhtMailbox || !controlQueue || !wifiQueue || !xQueueSet ||
      !xOLEDMutex || !xFireSemaphore || !xLightSemaphore || !xSwitch1Semaphore ||
      !xSwitch2Semaphore || !xSwitch1DebounceTimer || !xSwitch2DebounceTimer || !xDHT11Timer) {
    Serial.println("Resource creation failed!");
    while (1);
  }

  // Add queues to queue set
  xQueueAddToSet(sensorQueue, xQueueSet);
  xQueueAddToSet(dhtMailbox, xQueueSet);

  // Create tasks
  xTaskCreate(sensorDataProcessingTask, "SensorTask", 4096, NULL, 2, NULL);
  xTaskCreate(controlTask, "ControlTask", 4096, NULL, 3, NULL);
  xTaskCreate(wifiGatekeeperTask, "WiFiTask", 4096, NULL, 2, NULL);

  // Start DHT11 timer
  xTimerStart(xDHT11Timer, 0);

  // Attach interrupts
  attachInterrupt(digitalPinToInterrupt(FIRE_SENSOR_PIN), fire_isr, CHANGE);
  attachInterrupt(digitalPinToInterrupt(LIGHT_SENSOR_PIN), light_isr, CHANGE);
  attachInterrupt(digitalPinToInterrupt(SWITCH1_PIN), switch1_isr, CHANGE);
  attachInterrupt(digitalPinToInterrupt(SWITCH2_PIN), switch2_isr, CHANGE);
}

void loop() {
  // Empty, as tasks handle all operations
}