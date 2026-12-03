#include <utility>
#include <map>

#include <Arduino.h>
#include <HTTPClient.h>

#include "variable.h"
#include "display.h"
#include "inet.h"
#include "telemetry.h"

/* ************************************************************************** */

namespace Telemetry {
	struct DeviceState {
		struct FullTime measure_time;
		struct FullTime first_try_time;
		SerialNumber first_try_serial;
		SerialNumber latest_serial;
		unsigned int retry_times;

		class String toJSON(void) const;
	};

	class String DeviceState::toJSON(void) const {
		class String result("{measure_time:\"");
		result.concat(this->measure_time.to_UTC_string());
		result.concat("\",first_try_time:\"");
		result.concat(this->first_try_time.to_UTC_string());
		result.concat("\",first_try_serial:");
		result.concat(this->first_try_serial);
		result.concat("\",latest_serial:");
		result.concat(this->latest_serial);
		result.concat(",retry_times:");
		result.concat(this->retry_times);
		result.concat("}");
		return result;
	}

	static std::map<Device, struct DeviceState> devices;

	static class String build_query(
		Device const device,
		SerialNumber const serial,
		struct FullTime const *const now
	)
	{
		class String query;
		query.concat(Variable::http_telemetry_query);
		query.concat("site=");
		query.concat(Variable::site_code);
		query.concat("&device=");
		query.concat(device);
		query.concat("&serial=");
		query.concat(serial);
		query.concat("&time=");
		query.concat(now->to_UTC_string());
		return query;
	}

	static class String build_body(
		Device const device,
		SerialNumber const serial,
		struct FullTime const *const now,
		struct FullTime const *const measure_time)
	{
		std::map<Device, Telemetry::DeviceState>::iterator iterator = devices.find(device);
		if (iterator != devices.end()) {
			struct DeviceState *const state = &iterator->second;
			if (state->measure_time == *measure_time) {
				state->latest_serial = serial;
				++state->retry_times;
				return state->toJSON();
			}
		}
		struct DeviceState const state = {
			.measure_time = *measure_time,
			.first_try_time = *now,
			.first_try_serial = serial,
			.latest_serial = serial,
			.retry_times = 0
		};
		devices.insert(std::pair(device, state));
		return state.toJSON();
	}

	void upload(
		Device const device,
		SerialNumber const serial,
		struct FullTime const *const measure_time)
	{
		if (!Variable::http_telemetry_host_path.length()) return;
		struct FullTime now;
		RTC::now(&now);
		class String URL;
		URL.concat(Variable::http_telemetry_host_path);
		URL.concat('?');
		class String const query = build_query(device, serial, &now);
		class String const body = build_body(device, serial, &now, measure_time);
		URL.concat(query);
		{
			COM_LOCK;
			COM::print("Telemetry to ");
			COM::println(URL);
		}
		std::unique_lock<std::mutex> lock{WIFI::mutex};
		class HTTPClient HTTP_client;
		HTTP_client.begin(URL);
		struct WIFI::build_authorization__result const authorization_result = WIFI::build_authorization(&query);
		if (authorization_result.enable) {
			HTTP_client.setAuthorizationType(authorization_result.type.c_str());
			HTTP_client.setAuthorization(authorization_result.credential.c_str());
		}
		signed int const HTTP_status = HTTP_client.POST(body);
		try {lock.unlock();} catch (...) {}
		DISPLAY_LOCK;
		Display::print("Telemetry: ");
		Display::println(HTTP_status);
	}
}

/* ************************************************************************** */
