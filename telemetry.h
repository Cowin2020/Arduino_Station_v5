#ifndef INCLUDE_TELEMETRY_H
#define INCLUDE_TELEMETRY_H

/* ************************************************************************** */

#include "basic.h"

/* ************************************************************************** */

namespace Telemetry {
	extern void upload(
		Device device,
		SerialNumber serial,
		struct FullTime const *measure_time
	);
}

/* ************************************************************************** */

#endif // INCLUDE_TELEMETRY_H
