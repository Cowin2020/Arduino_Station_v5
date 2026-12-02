#include <mutex>

#include <Arduino.h>
#include <base64.h>
#include <HTTPClient.h>
#include <SHA256.h>

#include "variable.h"
#include "display.h"
#include "device.h"
#include "daemon.h"
#include "inet.h"

/* ************************************************************************** */

namespace WIFI {
	static char const *const *const upload_names[] = HTTP_UPLOAD_FIELDS;

	void initialize(void) {
		if (Variable::enable_gateway) {
			WiFi.mode(WIFI_STA);
			WiFi.begin(Variable::wifi_ssid, Variable::wifi_pass);
		}
		else {
			WiFi.mode(WIFI_OFF);
		}
	}

	static class String status_message(signed int const WiFi_status) {
		switch (WiFi_status) {
		case WL_NO_SHIELD:
			return String("WiFi no shield");
		case WL_STOPPED:
			return String("WiFi stopped");
		case WL_IDLE_STATUS:
			return String("WiFi idle");
		case WL_NO_SSID_AVAIL:
			return String("WiFi no SSID");
		case WL_SCAN_COMPLETED:
			return String("WiFi scan completed");
		case WL_CONNECTED:
			return String("WiFi connected [") + WiFi.localIP().toString() + "]";
		case WL_CONNECT_FAILED:
			return String("WiFi connect failed");
		case WL_CONNECTION_LOST:
			return String("WiFi connection lost");
		case WL_DISCONNECTED:
			return String("WiFi disconnected");
		default:
			return String("WiFi status: ") + String(WiFi_status);
		}
	}

	bool ready(void) {
		return WiFi.status() == WL_CONNECTED;
	}

	static void build_authorization(
		class HTTPClient *const HTTP_client,
		class String const *const URL,
		size_t const query
	) {
		if (Variable::http_authorization_pass.length()) {
			if (Variable::http_authorization_user.length()) {
				SHA256 sha256;
				sha256.update(Variable::http_authorization_user.c_str(), Variable::http_authorization_user.length());
				sha256.update(URL->c_str() + query, URL->length() - query);
				sha256.update(Variable::http_authorization_user.c_str(), Variable::http_authorization_user.length());
				char hash[sha256.hashSize()];
				sha256.finalize(hash, sizeof hash);
				class String pair(Variable::http_authorization_pass);
				pair.concat(':');
				pair.concat(hash, sizeof hash);
				class String const credential(base64::encode(pair));
				HTTP_client->setAuthorizationType(Variable::http_authorization_type.c_str());
				HTTP_client->setAuthorization(credential.c_str());
			}
			else {
				HTTP_client->setAuthorizationType(Variable::http_authorization_type.c_str());
				HTTP_client->setAuthorization(Variable::http_authorization_pass.c_str());
			}
		}
	}

	static void build_upload_querystring(
		class String *const URL,
		class Data const *const data,
		enum Setting::sensor const sensor)
	{
		if (!Setting::active_sensor(sensor).has_value()) return;
		char const *const *name = upload_names[static_cast<size_t>(sensor)];
		void const *value = data->device_pointer<void const>(sensor);
		Setting::SensorField const *field = Setting::sensor_fields[static_cast<size_t>(sensor)];
		size_t p = 0;
		while (field->access.size) {
			URL->concat('&');
			URL->concat(*name);
			URL->concat('=');
			URL->concat(field->access.write(value));
			++name;
			value = pointer_offset<void const, void const>(value, field->access.size);
			++field;
		}
	}

	struct upload__result upload(Device const device, SerialNumber const serial, class Data const *const data) {
		static std::mutex mutex;
		signed int const WiFi_status = WiFi.status();
		if (WiFi_status != WL_CONNECTED) {
			DISPLAY_LOCK;
			Display::print("No WiFi: ");
			Display::println(status_message(WiFi.status()));
			return {.upload_success = false};
		}
		std::unique_lock<std::mutex> lock{mutex};
		class String URL(Variable::http_upload_host_path);
		URL.concat('?');
		size_t const query = URL.length();
		URL.concat(Variable::http_upload_query);
		URL.concat(Variable::http_upload_field_site);
		URL.concat('=');
		URL.concat(Variable::site_code);
		URL.concat('&');
		URL.concat(Variable::http_upload_field_device);
		URL.concat('=');
		URL.concat(String(device));
		URL.concat('&');
		URL.concat(Variable::http_upload_field_serial);
		URL.concat('=');
		URL.concat(String(serial));
		URL.concat('&');
		URL.concat(Variable::http_upload_field_time);
		URL.concat('=');
		URL.concat(data->get_time()->to_UTC_string());
		unsigned int const num_of_sensors = static_cast<unsigned int>(Setting::sensor::num_of_sensors);
		for (unsigned int sensor = 1; sensor < num_of_sensors; ++sensor)
			build_upload_querystring(&URL, data, static_cast<enum Setting::sensor>(sensor));
		{
			OLED_LOCK;
			COM::print("Upload to ");
			COM::println(URL);
		}
		class HTTPClient HTTP_client;
		HTTP_client.begin(URL);
		build_authorization(&HTTP_client, &URL, query);
		signed int const HTTP_status = HTTP_client.GET();
		lock.unlock();
		{
			DISPLAY_LOCK;
			Display::print("HTTP status: ");
			Display::println(HTTP_status);
		}
		if (!(HTTP_status >= 200 && HTTP_status < 300))
			return {.upload_success = false};
		if (HTTP_status != 200)
			return {.upload_success = true, .update_configuration = false};
		signed int const size = HTTP_client.getSize();
		if (size < 0 || size > HTTP_RESPONE_SIZE)
			return {.upload_success = true, .update_configuration = false};
		class Configuration configuration;
		if (!configuration.decode(HTTP_client.getString())) {
			COM::println("WARN: Configuration syntax error");
			return {.upload_success = true, .update_configuration = false};
		}
		return {.upload_success = true, .update_configuration = true, .configuration = configuration};
	}

	void loop(void) {
		static bool first_WiFi = false;
		static wl_status_t last_WiFi = WL_IDLE_STATUS;
		if (Variable::enable_gateway) {
			wl_status_t this_WiFi = WiFi.status();
			if (this_WiFi != last_WiFi) {
				COM::print("WiFi status: ");
				COM::println(status_message(WiFi.status()));
				if (this_WiFi == WL_CONNECTED && !first_WiFi) {
					first_WiFi = true;
					NTP::initialize();
				}
				switch (this_WiFi) {
					case WL_NO_SSID_AVAIL:
					case WL_CONNECT_FAILED:
					case WL_CONNECTION_LOST:
					case WL_DISCONNECTED:
						WiFi.begin(Variable::wifi_ssid, Variable::wifi_pass);
				}
				last_WiFi = this_WiFi;
			}
			if (this_WiFi == WL_CONNECTED)
				NTP::synchronize();
		}
	}
}

/* ************************************************************************** */
