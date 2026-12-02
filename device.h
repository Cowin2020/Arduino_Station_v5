#ifndef INCLUDE_DEVICE_H
#define INCLUDE_DEVICE_H

#include <mutex>
#include <optional>
#include <map>

#include <NTPClient.h>
#include <WiFi.h>

#include "config_device.h"
#include "basic.h"

/* ************************************************************************** */

extern std::mutex device_mutex;
extern std::mutex serial_mutex;

#define DEVICE_LOCK std::lock_guard<std::mutex> DEVICE_LOCK__variable{device_mutex}

#if defined(ENABLE_COM_OUTPUT)
	#define COM_LOCK std::lock_guard<std::mutex> COM_LOCK__variable{serial_mutex}
#else
	#define COM_LOCK
#endif

#if defined(ENABLE_OLED_OUTPUT)
	#define OLED_LOCK DEVICE_LOCK
#else
	#define OLED_LOCK
#endif

#if defined(ENABLE_COM_OUTPUT) || defined(ENABLE_OLED_OUTPUT)
	#define DISPLAY_LOCK COM_LOCK; DEVICE_LOCK
#else
	#define DISPLAY_LOCK
#endif

#if defined(NDEBUG)
	#define DEBUG_LOCK
#else
	#define DEBUG_LOCK COM_LOCK
#endif

namespace Setting {
	enum sensor {
		battery   = 1,
		Dallas    = 2,
		SHT40     = 3,
		BME280    = 4,
		LTR390    = 5,
		turbidity = 6,
		pH        = 7,
		num_of_sensors
	};
	enum battery {
		LC709203F = 1,
		MAX17043  = 2,
		MAX17048  = 3
	};
	enum LTR390 {
		ALS     = 1,
		UVS     = 2,
		ALS_UVS = 3
	};

	extern class std::optional<unsigned int> active_sensors[static_cast<size_t>(sensor::num_of_sensors)];
	inline class std::optional<unsigned int> active_sensor(enum sensor const sensor) {
		return active_sensors[static_cast<size_t>(sensor)];
	}

	struct FieldAccess {
		size_t size;
		bool (*read)(void *memory, char const *string);
		class String (*write)(void const *memory);
		class String (*print)(void const *memory);
	};

	struct SensorField {
		struct FieldAccess access;
		char const *unit;
		char const *label;
		char const *description;
	};

	extern struct SensorField const *const sensor_fields[];

	extern void save(std::map<unsigned int, unsigned int> *map);
	extern void load(std::map<unsigned int, unsigned int> const *map);
}

namespace RTC {
	extern bool initialize(void);
	extern void set(struct FullTime const* fulltime);
	extern bool now(struct FullTime *fulltime);
}

namespace NTP {
	extern void initialize(void);
	extern bool now(struct FullTime *fulltime);
	extern void synchronize(void);
}

class Data {
private:
	struct FullTime time;

public:
	static size_t total_size;
	static size_t offset[static_cast<unsigned int>(Setting::sensor::num_of_sensors)];

	static void initialize(void);

	template <typename T>
	inline T const *device_pointer(enum Setting::sensor const sensor) const {
		return pointer_offset<T const, class Data const>(this, offset[static_cast<size_t>(sensor)]);
	}
	template <typename T>
	inline T *device_pointer(enum Setting::sensor const sensor) {
		return pointer_offset<T, class Data>(this, offset[static_cast<size_t>(sensor)]);
	}

	inline struct FullTime const *get_time(void) const {
		return &this->time;
	}
	inline struct FullTime *get_time(void) {
		return &this->time;
	}

	void writeln(class Print *print) const;
	bool readln(class Stream *stream);
	void println(void) const;
	void dashboard(void) const;
};

namespace Sensor {
	extern bool initialize(void);
	extern bool measure(class Data *data);
}

/* ************************************************************************** */

#endif // INCLUDE_DEVICE_H
