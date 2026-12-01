#include <cstring>

#include <Fonts/FreeMono9pt7b.h>

#include "display.h"
#include "device.h"

/* ************************************************************************** */

#ifdef ENABLE_LED
	namespace LED {
		void initialize(void) {
			pinMode(LED_BUILTIN, OUTPUT);
			digitalWrite(LED_BUILTIN, LOW);
		}

		void flash(void) {
			static bool light = true;
			digitalWrite(LED_BUILTIN, light ? HIGH : LOW);
			light = !light;
			delay(200);
		}
	}
#endif

namespace COM {
	#ifdef ENABLE_COM_OUTPUT
		void initialize(void) {
			//	if (CPU_frequency && CPU_frequency < 80)
			//		Serial.begin(COM_BAUD * 80 / CPU_frequency);
			//	else
			//		Serial.begin(COM_BAUD);
			Serial.begin(COM_BAUD);
		}

		void dump(char const *const label, void const *const memory, size_t const size) {
			Serial.printf("%s (%04X)", label, size);
			for (size_t i = 0; i < size; ++i) {
				unsigned char const c = reinterpret_cast<unsigned char const *>(memory)[i];
				Serial.printf(" %02X", c);
			}
			Serial.write('\n');
		}
	#endif
}

namespace OLED {
	Adafruit_SSD1306 SSD1306(OLED_WIDTH, OLED_HEIGHT);

	void turn_on(void) {
		OLED_LOCK(oled_lock);
		SSD1306.ssd1306_command(SSD1306_DISPLAYON);
	}

	void turn_off(void) {
		OLED_LOCK(oled_lock);
		SSD1306.ssd1306_command(SSD1306_DISPLAYOFF);
	}

	void initialize(void) {
		#if defined(ENABLE_OLED_OUTPUT)
			OLED_LOCK(oled_lock);
			SSD1306.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR);
			SSD1306.setRotation(OLED_ROTATION);
			SSD1306.invertDisplay(false);
			SSD1306.setTextColor(SSD1306_WHITE, SSD1306_BLACK);
			SSD1306.setTextSize(1);
			SSD1306.clearDisplay();
			SSD1306.display();
			SSD1306.setCursor(0, 0);
		#else
			OLED_LOCK(oled_lock);
			std::lock_guard<std::mutex> lock(mutex);
			SSD1306.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR);
			turn_off();
		#endif
	}

	#if defined(ENABLE_OLED_OUTPUT)
		void large_font(void) {
			OLED_LOCK(oled_lock);
			SSD1306.setFont(&FreeMono9pt7b);
		}

		bool check_switch(void) {
			#if !defined(ENABLE_OLED_OUTPUT)
				return false;
			#elif !defined(ENABLE_OLED_SWITCH)
				return true;
			#else
				static bool switched_off = false;
				if (digitalRead(ENABLE_OLED_SWITCH) == LOW) {
					if (!switched_off) {
						switched_off = true;
						OLED::turn_off();
						DEBUG_LOCK(debug_lock);
						Debug::println("DEBUG: OLED switch off");
					}
					return false;
				}
				else {
					if (switched_off) {
						switched_off = false;
						OLED::turn_on();
						DEBUG_LOCK(debug_lock);
						Debug::println("DEBUG: OLED switch on");
					}
					return true;
				}
			#endif
		}

		void copy_half(void) {
			uint8_t *const m = SSD1306.getBuffer();
			size_t const W2 = OLED_WIDTH >> 1;
			size_t const H8 = OLED_HEIGHT >> 3;
			switch (SSD1306.getRotation()) {
			case 0:
			case 1:
				for (size_t y = 0; y < H8; ++y) {
					uint8_t *const p = m + y * OLED_WIDTH;
					uint8_t *const p2 = p + W2;
					std::memcpy(p2, p, W2);
					std::memset(p, 0, W2);
				}
				break;
			case 2:
			case 3:
				for (size_t y = 0; y < H8; ++y) {
					uint8_t *const p = m + y * OLED_WIDTH;
					uint8_t *const p2 = p + W2;
					std::memcpy(p, p2, W2);
					std::memset(p2, 0, W2);
				}
			}
		}
	#endif
}

#if !defined(NDEBUG)
	namespace Debug {
		void print_thread(char const *const message) {
			DEBUG_LOCK(debug_lock);
			Debug::print(message);
			Debug::print(" core=");
			Debug::print(xPortGetCoreID());
			Debug::print(" stack=");
			Debug::println(uxTaskGetStackHighWaterMark(nullptr));
			Debug::flush();
		}
}
#endif

/* ************************************************************************** */
