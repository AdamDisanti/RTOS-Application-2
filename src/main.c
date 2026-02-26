/* --------------------------------------------------------------
   Application: 02
   Adam Disanti
   Real Time Systems - Sp 2026
   Space Systems Theme: Beacon + Telemetry + Solar Flare Monitor

   Goals:
   - Add a 3rd task that reads the light sensor at a fixed rate
   - Use task priorities so sensor task preempts the other tasks
   - Compare vTaskDelay (relative timing) vs vTaskDelayUntil (fixed periodic timing)
  ---------------------------------------------------------------*/

#include <stdio.h>
#include <stdbool.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/adc.h"

// LED is on GPIO4
#define LED_PIN GPIO_NUM_4

// Light sensor AO is on GPIO32 (matches Wokwi wiring)
// GPIO32 maps to ADC1_CHANNEL_4 on ESP32 when using ADC1
#define LDR_PIN GPIO_NUM_32
#define LDR_ADC_CHANNEL ADC1_CHANNEL_4

// Toggle LED every 500ms (1s blink period)
#define LED_ON_MS 500
#define LED_OFF_MS 500

// Print the task every 1 second (heartbeat/status message)
#define PRINT_PERIOD_MS 1000

// Fixed sampling rate of 500ms for the light sensor
#define SENSOR_PERIOD_MS 500

// Average window of 10 readings. Avoids false alarm from a signal spike
#define AVG_WINDOW 10

// Solar flare alert message triggered at 20k lux reading
#define SOLAR_FLARE_LUX_THRESHOLD 20000.0f

// Wokwi photoresistor model constants (defaults from Wokwi docs)
// GAMMA controls curve slope, RL10 is resistance at 10 lux (kilo-ohms)
#define GAMMA 0.7f
#define RL10  50.0f

#define VCC 3.3f

// Pin tasks to core 1 so scheduling is easier to observe
#define CORE_ID 1

// Task priorities: sensor is highest so it preempts the other tasks when it wakes up
#define PRIO_LED    1   // Low priority for blink LED task
#define PRIO_PRINT  2   // Medium priority for print task
#define PRIO_SENSOR 3   // High priority for sensor sampling

// Convert FreeRTOS ticks to milliseconds (used for debugging/printing)
static inline uint32_t ticks_to_ms(TickType_t ticks) {
  return (uint32_t)(ticks * portTICK_PERIOD_MS);
}

// Convert raw ADC (0 to 4095) to voltage (0 to 3.3V)
static inline float adc_raw_to_voltage(int raw) {
  return ((float)raw / 4095.0f) * VCC;
}

// Compute LDR resistance using voltage divider math
// Module uses a fixed 10k resistor and an LDR in series, AO reads the midpoint voltage
// Rldr = Rfixed * Vmeas / (VCC - Vmeas)
static inline float voltage_to_resistance(float v_meas) {
  const float R_FIXED = 10000.0f;  // 10k resistor inside the module

  // Prevent divide-by-zero when v_meas gets extremely close to VCC
  if (v_meas >= (VCC - 0.001f)) return INFINITY;

  // If voltage is near 0V, LDR looks like very small resistance in this model
  if (v_meas <= 0.001f) return 0.0f;

  return R_FIXED * (v_meas / (VCC - v_meas));
}

// Convert resistance to lux using Wokwi’s model constants (GAMMA and RL10)
// RL10 is in kilo-ohms, so multiply by 1e3 to convert to ohms
static inline float resistance_to_lux(float r_ldr) {
  if (r_ldr <= 0.0f) return INFINITY;

  float numerator = (RL10 * 1e3f) * powf(10.0f, GAMMA);
  float lux = powf(numerator / r_ldr, (1.0f / GAMMA));

  return lux;
}

// LED blink task (uses vTaskDelay)
// vTaskDelay is a relative delay, so small drift is okay for an LED beacon
void led_task(void *pvParameters) {
  bool led_on = false;

  while (1) {
    // Toggle state each loop
    led_on = !led_on;

    // Drive GPIO: 1 = ON, 0 = OFF
    gpio_set_level(LED_PIN, led_on ? 1 : 0);

    // Wait 500ms ON or 500ms OFF (1 Hz total blink)
    vTaskDelay(pdMS_TO_TICKS(led_on ? LED_ON_MS : LED_OFF_MS));
  }

  vTaskDelete(NULL);
}

// Print task (uses vTaskDelay)
// This prints a heartbeat message once per second
// This task is not critical, so it can be delayed slightly by the sensor task
void print_status_task(void *pvParameters) {
  TickType_t last_tick = xTaskGetTickCount();
  uint32_t msg_count = 0;

  while (1) {
    TickType_t now = xTaskGetTickCount();
    uint32_t dt_ms = ticks_to_ms(now - last_tick);
    last_tick = now;

    // Print timestamp and measured period for timing analysis
    printf("[STATUS] t=%lums | period=%lums | msg=%lu | spacecraft OK\n",
           (unsigned long)ticks_to_ms(now),
           (unsigned long)dt_ms,
           (unsigned long)msg_count++);

    // Wait ~1 second (relative delay)
    vTaskDelay(pdMS_TO_TICKS(PRINT_PERIOD_MS));
  }

  vTaskDelete(NULL);
}

// Sensor task (uses vTaskDelayUntil)
// vTaskDelayUntil keeps a fixed schedule for stable sampling
// This task has the highest priority and should preempt LED/PRINT when it wakes up
void sensor_task(void *pvParameters) {
  // Store last AVG_WINDOW lux readings for a moving average
  float lux_buf[AVG_WINDOW] = {0};
  int idx = 0;
  float sum = 0.0f;

  // Pre-fill the buffer so average is useful right away
  for (int i = 0; i < AVG_WINDOW; i++) {
    int raw = adc1_get_raw(LDR_ADC_CHANNEL);
    float v = adc_raw_to_voltage(raw);
    float r = voltage_to_resistance(v);
    float lux = resistance_to_lux(r);

    lux_buf[i] = lux;
    sum += lux;
  }

  // Sensor runs every 500ms
  const TickType_t periodTicks = pdMS_TO_TICKS(SENSOR_PERIOD_MS);

  // lastWakeTime is set.
  // FreeRTOS updates it internally each cycle
  TickType_t lastWakeTime = xTaskGetTickCount();

  uint32_t sample_count = 0;

  while (1) {
    // Read raw ADC value (0 to 4095)
    int raw = adc1_get_raw(LDR_ADC_CHANNEL);

    // Conversion. raw -> voltage -> resistance -> lux
    float v = adc_raw_to_voltage(raw);
    float r = voltage_to_resistance(v);
    float lux = resistance_to_lux(r);

    // Clamp non-finite values so prints don’t explode
    if (!isfinite(lux)) lux = 1e9f;

    // Update moving average
    sum -= lux_buf[idx];
    lux_buf[idx] = lux;
    sum += lux;
    idx = (idx + 1) % AVG_WINDOW;

    float avg_lux = sum / (float)AVG_WINDOW;

    // light too bring means solar flare
    if (avg_lux > SOLAR_FLARE_LUX_THRESHOLD) {
      printf("**ALERT** [SOLAR FLARE ALERT] avg_lux=%.1f > %.1f | raw=%d | V=%.2fV\n",
             avg_lux, SOLAR_FLARE_LUX_THRESHOLD, raw, v);
    } else {
      // Print sensor debug but not every cycle (avoid console spam)
      if ((sample_count % 4) == 0) {
        printf("[SENSOR] avg_lux=%.1f | raw=%d | V=%.2fV | Rldr=%.0f ohm\n",
               avg_lux, raw, v, r);
      }
    }

    sample_count++;

    // Delay of 500ms
    // Bonus part. If we comment this line out, the other tasks will
    // be starved and the console will be spammed with sensor readings.
    vTaskDelayUntil(&lastWakeTime, periodTicks);
  }

  vTaskDelete(NULL);
}

void app_main(void) {
  // Initialize LED GPIO as output
  gpio_reset_pin(LED_PIN);
  gpio_set_direction(LED_PIN, GPIO_MODE_OUTPUT);
  gpio_set_level(LED_PIN, 0);

  // Initialize LDR pin as input (AO is analog, but we still set GPIO input mode)
  gpio_reset_pin(LDR_PIN);
  gpio_set_direction(LDR_PIN, GPIO_MODE_INPUT);

  // Configure ADC1 to read analog values from GPIO32 (12-bit resolution)
  adc1_config_width(ADC_WIDTH_BIT_12);

  // Set attenuation so ADC can read closer to full 0 to 3.3V range
  adc1_config_channel_atten(LDR_ADC_CHANNEL, ADC_ATTEN_DB_11);

  // Print startup info so we can verify pins, timing, and priorities quickly
  printf("\n--- Application 2: Space Systems (Preemptive Scheduling) ---\n");
  printf("LED_PIN=%d | LDR_PIN=%d | LDR_ADC_CHANNEL=ADC1_CH4\n", (int)LED_PIN, (int)LDR_PIN);
  printf("Priorities: LED=%d, PRINT=%d, SENSOR=%d (sensor preempts)\n",
         PRIO_LED, PRIO_PRINT, PRIO_SENSOR);
  printf("Periods: LED=1Hz, PRINT=1s, SENSOR=500ms fixed\n");
  printf("Solar flare threshold: %.1f lux\n\n", SOLAR_FLARE_LUX_THRESHOLD);

  // Create tasks to core 1 so all scheduling happens on one core
  xTaskCreatePinnedToCore(led_task, "LED", 2048, NULL, PRIO_LED, NULL, CORE_ID);
  xTaskCreatePinnedToCore(print_status_task, "STATUS", 2048, NULL, PRIO_PRINT, NULL, CORE_ID);

  // Sensor task uses more stack because it does math + holds an averaging buffer
  xTaskCreatePinnedToCore(sensor_task, "SENSOR", 4096, NULL, PRIO_SENSOR, NULL, CORE_ID);
}