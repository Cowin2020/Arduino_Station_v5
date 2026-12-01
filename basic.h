#ifndef INCLUDE_BASIC_H
#define INCLUDE_BASIC_H

/* ************************************************************************** */

#include <cstddef>
#include <cstdint>

#include <WString.h>

/* ************************************************************************** */

typedef unsigned long int Millisecond;
typedef signed char Hour;

typedef uint8_t Device;
typedef uint32_t SerialNumber;

template<typename TO, typename FROM>
inline static TO *pointer_offset(FROM *const from, size_t const offset) {
	return reinterpret_cast<TO *>(reinterpret_cast<char *>(from) + offset);
}

template<typename TO, typename FROM>
inline static TO const *pointer_offset(FROM const *const from, size_t const offset) {
	return reinterpret_cast<TO const *>(reinterpret_cast<char const *>(from) + offset);
}

unsigned int parse_uint(char const **next);
signed int parse_sint(char const **next);
extern size_t append_buffer(char *buffer, char const *string);
extern size_t append_buffer(char *buffer, class String const &string);

struct [[gnu::packed]] FullTime {
	unsigned short int year;
	unsigned char month;
	unsigned char day;
	unsigned char hour;
	unsigned char minute;
	unsigned char second;

	String to_UTC_string(void) const;
	String to_local_string(void) const;
	explicit operator String(void) const {
		return this->to_UTC_string();
	}
	struct FullTime &operator +=(signed int timezone_hours);
};

class Configuration {
public:
	unsigned int measure_interval;
	Configuration(void);
	bool decode(class String const &string);
	void apply(void) const;
};

/* ************************************************************************** */

#endif // INCLUDE_BASIC_H
