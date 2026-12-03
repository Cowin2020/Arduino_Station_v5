#ifndef INCLUDE_INET_H
#define INCLUDE_INET_H

/* ************************************************************************** */

#include "device.h"

/* ************************************************************************** */

namespace WIFI {
	extern std::mutex mutex;

	extern void initialize(void);
	extern bool ready(void);

	struct build_authorization__result {
		bool enable;
		class String type;
		class String credential;
	};
	extern struct build_authorization__result build_authorization(
		class String const *query);

	struct upload__result {
		bool upload_success;
		bool update_configuration;
		class Configuration configuration;
	};
	extern struct upload__result upload(
		Device device,
		SerialNumber serial,
		class Data const *data
	);

	extern void loop(void);
}

/* ************************************************************************** */

#endif // INCLUDE_INET_H
