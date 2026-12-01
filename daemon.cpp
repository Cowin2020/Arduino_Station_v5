#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>
#include <chrono>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>

#include <RNG.h>

#include "variable.h"
#include "display.h"
#include "device.h"
#include "comm.h"
#include "sdcard.h"
#include "inet.h"
#include "daemon.h"

/* ************************************************************************** */

#if !defined(SEND_INTERVAL)
	#define SEND_INTERVAL (ACK_TIMEOUT * 2)
#endif

#if !defined(OLED_ROTATION) || !(OLED_ROTATION & 1)
	#define OLED_HORIZONAL
#endif

/*
Random number in integer type TYPE.
*/
template <typename TYPE>
static TYPE rand_int(void) {
	TYPE x;
	RNG.rand((uint8_t *)&x, sizeof x);
	return x;
}

/* ************************************************************************** */

namespace DAEMON {
	static esp_pthread_cfg_t esp_pthread_cfg;

	/*
	Delay milliseconds using thread library.
	*/
	void thread_delay(Millisecond const ms) {
		//	TickType_t const ticks = ms / portTICK_PERIOD_MS;
		TickType_t const ticks = pdMS_TO_TICKS(ms);
		vTaskDelay(ticks>0 ? ticks : 1);
		//	std::this_thread::sleep_for(std::chrono::duration<Millisecond, std::milli>(ms));
	}

	/*
	Let other threads to run.
	*/
	static void yield(void) {
		vTaskDelay(1);
		//	taskYIELD();
		//	sched_yield();
		//	std::this_thread::yield();
	}

	void Alarm::notify(void) {
		wake.store(true);
		condition_variable.notify_all();
	}

	/*
	Scheduler traces sleep/wake statues of every "daemon"s.
	*/
	namespace Schedule {
		/*
		Data structure to trace sleep/wake timing.
		*/
		struct Timer {
			/* Notify the alarm when to wake up the daemon.  */
			struct Alarm *alarm;
			Millisecond start, duration;
			#if !defined(NDEBUG)
				class String name;
			#endif
			void notify(void);
			//	void writeln(class Print *print) const;
		};

		void Timer::notify(void) {
			duration = 0;
			alarm->notify();
		}

		//	void Timer::writeln(class Print *const print) const {
		//		print->print("Timer{start=");
		//		print->print(start);
		//		print->print(", duration=");
		//		print->print(duration);
		//		print->print(", name=\"");
		//		print->print(name);
		//		print->println("\"}");
		//	}

		/* This alarm is for the scheduler */
		static struct Alarm alarm;
		/* Timer list of daemons */
		static std::vector<struct Timer> timer_list;
		/* MutEx of the scheduler */
		static std::mutex timer_mutex;

		void add_timer(struct Alarm *const timer_alarm, char const *const name) {
			std::lock_guard<std::mutex> lock(timer_mutex);
			timer_alarm->sleepless.store(false);
			struct Timer const timer {
				.alarm = timer_alarm,
				.start = 0,
				.duration = 0
				#if !defined(NDEBUG)
					,
					.name = String(name)
				#endif
			};
			timer_list.push_back(timer);
		}

		void remove_timer(struct Alarm *const timer_alarm) {
			std::lock_guard<std::mutex> lock(timer_mutex);
			for (size_t i = 0; i < timer_list.size(); ++i)
				if (timer_list[i].alarm == timer_alarm) {
					timer_list[i] = timer_list[timer_list.size()-1];
					timer_list.pop_back();
					alarm.notify();
					break;
				}
		}

		void wake_timer(struct Alarm *const timer_alarm) {
			std::lock_guard<std::mutex> lock(timer_mutex);
			for (size_t i = 0; i < timer_list.size(); ++i)
				if (timer_list[i].alarm == timer_alarm) {
					struct Timer *timer = &timer_list[i];
					//	#if !defined(NDEBUG) && defined(ENABLE_COM_OUTPUT)
					//		{
					//			DEBUG_LOCK(debug_lock);
					//			COM::print("DEBUG: wake_timer timer=");
					//			timer->writeln(&Serial);
					//		}
					//	#endif
					timer->notify();
					break;
				}
		}

		/*
		Put the thread to sleep, and then woken up by an alarm after a duration.
		*/
		static void sleep(struct Alarm *const timer_alarm, Millisecond const duration) {
			{
				DEBUG_LOCK(debug_lock);
				Debug::print("DEBUG: DAEMON::Schedule sleep duration=");
				Debug::println(duration);
			}
			{
				Millisecond now = millis();
				std::lock_guard<std::mutex> lock(timer_mutex);
				for (struct Timer &timer: timer_list)
					if (timer.alarm == timer_alarm) {
						timer.start = now;
						timer.duration = duration;
						goto bed;
					}
				COM::println("ERROR: DAEMON::Schedule::sleep unregistered condition");
				return;
			}
		bed:
			timer_alarm->wake.store(false);
			alarm.notify();
			std::unique_lock<std::mutex> lock(timer_alarm->mutex);
			timer_alarm->condition_variable.wait_for(
				lock,
				std::chrono::duration<Millisecond, std::milli>(duration),
				[timer_alarm] {return timer_alarm->wake.load();}
			);
		}

		/*
		Put the thread to sleep, but prevent the CPU to go into sleep mode.
		*/
		static void idle(struct Alarm *const timer_alarm, Millisecond const duration) {
			timer_alarm->sleepless.store(true);
			sleep(timer_alarm, duration);
			timer_alarm->sleepless.store(false);
		}

		static void loop(void) {
			thread_delay(START_DELAY + IDLE_INTERVAL);
			for (;;)
				try {
					//	{
					//		DEBUG_LOCK(debug_lock);
					//		Debug::println("DEBUG: DAEMON::Schedule loop");
					//	}
					alarm.wake.store(false);
					bool awake = false;
					struct Timer const *soonest = nullptr;
					bool sleepless = false;
					Millisecond const now = millis();
					{
						std::lock_guard<std::mutex> lock(timer_mutex);
						for (struct Timer &timer: timer_list) {
							if (timer.alarm->sleepless.load())
								sleepless = true;
							if (!timer.duration)
								awake = true;
							else if (timer.duration <= now - timer.start) {
								timer.duration = 0;
								timer.alarm->notify();
								awake = true;
							}
							else if (
								(soonest == nullptr && timer.duration > 0) ||
								timer.start + timer.duration - now < soonest->start + soonest->duration - now
							)
								soonest = &timer;
						}
					}
					if (!awake && soonest != nullptr) {
						Millisecond duration = soonest->start + soonest->duration - now;
						if (duration > Variable::measure_interval + DASHBOARD_INTERVAL + SEND_INTERVAL) {
							DEBUG_LOCK(debug_lock);
							Debug::print("DEBUG: DAEMON::Schedule::loop great sleep ");
							Debug::print(duration);
							Debug::println("ms");
							duration = Variable::measure_interval;
						}
						if (Variable::enable_sleep && !Variable::enable_gateway && !sleepless && duration > SLEEP_MARGIN) {
							{
								DEBUG_LOCK(debug_lock);
								Debug::print("DEBUG: DAEMON::Schedule::loop sleep ");
								Debug::print(duration);
								Debug::println("ms");
								Debug::flush();
							}
							{
								DEVICE_LOCK(device_lock);
								LORA::sleep();
								esp_sleep_enable_timer_wakeup(1000 * (duration - SLEEP_MARGIN));
								esp_light_sleep_start();
								LORA::wake();
							}
							yield();
						}
						else
							thread_delay(duration);
					}
					else {
						{
							DEBUG_LOCK(debug_lock);
							Debug::println("DEBUG: DAEMON::Schedule::loop wait");
						}
						std::unique_lock<std::mutex> lock(alarm.mutex);
						alarm.condition_variable.wait_for(
							lock,
							std::chrono::duration<Millisecond, std::milli>(
								#if defined(SEND_IDLE_INTERVAL) && SEND_IDLE_INTERVAL > SEND_INTERVAL
									SEND_IDLE_INTERVAL
								#else
									SEND_INTERVAL
								#endif
							),
							[] {return alarm.wake.load();}
						);
					}
				}
				catch (...) {
					COM::println("ERROR: DAEMON::Schedule::loop exception thrown");
				}
		}
	}

	/*
	Check LoRa device.  It runs as long as the device is not sleeping.
	*/
	namespace LoRa {
		[[noreturn]]
		void loop(void) {
			for (;;)
				try {
					LORA::Receive::packet();
					yield();
				}
				catch (...) {
					COM::println("ERROR: DAEMON::LoRa::loop exception thrown");
				}
		}
	}

	/*
	Send current time through LoRa for synchronization of real-time-clock.
	Only run on gateway.
	*/
	namespace Time {
		static struct Alarm alarm;

		void run(void) {
			alarm.notify();
			yield();
		}

		[[noreturn]]
		void loop(void) {
			Schedule::add_timer(&alarm, "DAEMON::Time");
			for (;;)
				try {
					//	{
					//		DEBUG_LOCK(debug_lock);
					//		Debug::println("DEBUG: DAEMON::Time loop");
					//	}
					struct FullTime fulltime;
					if (NTP::now(&fulltime)) {
						RTC::set(&fulltime);
						LORA::Send::TIME(false, &fulltime);

						OLED_LOCK(oled_lock);
						OLED::clear();
						Display::print("Synchronize: ");
						Display::println(String(fulltime));
						OLED::display();
					}
					Schedule::sleep(&alarm, SYNCHONIZE_INTERVAL);
				}
				catch (...) {
					COM::println("ERROR: DAEMON::Time::loop exception thrown");
				}
		}
	}

	/*
	Ask for synchonization of real-time-clock.
	Not run on gateway.
	*/
	namespace AskTime {
		static std::atomic<Millisecond> last_synchronization(0);
		static struct Alarm alarm;

		void synchronized(void) {
			last_synchronization = millis();
		}

		[[noreturn]]
		void loop(void) {
			Schedule::add_timer(&alarm, "DAEMON::AskTime");
			thread_delay(SYNCHONIZE_TIMEOUT);
			for (;;)
				try {
					//	{
					//		DEBUG_LOCK(debug_lock);
					//		Debug::println("DEBUG: DAEMON::AskTime loop");
					//	}
					LORA::Send::ASKTIME(false, Variable::device_id);
					Schedule::idle(&alarm, SYNCHONIZE_TIMEOUT);
					uint16_t const variation = rand_int<uint16_t>();
					Schedule::sleep(&alarm, SYNCHONIZE_INTERVAL + variation);
				}
				catch (...) {
					COM::println("ERROR: DAEMON::AskTime::loop exception thrown");
				}
		}
	}

	/*
	Upload data to gateway through LoRa.
	*/
	namespace Push {
		static struct Alarm alarm;
		static std::atomic<SerialNumber> current_serial(0);
		static std::atomic<SerialNumber> acked_serial(0);
		static std::atomic<bool> send_success;
		#if !defined(ENABLE_SDCARD)
			static std::mutex mutex;
			static bool filled = false;
			static class Data *last_data = nullptr;
		#endif

		bool initialize(void) {
			#if !defined(ENABLE_SDCARD)
				if (last_data != nullptr) free(last_data);
				last_data = static_cast<class Data *>(malloc(Data::total_size));
				if (last_data == nullptr) {
					Display::println("No memory to store measurement data");
					return false;
				}
			#endif
			return true;
		}

		static void wake(void) {
			Schedule::wake_timer(&alarm);
		}

		/*
		Add a data record to be sent.
		The data is stored in SD card if possible, or in a single variable.
		*/
		static void add_data(class Data const *const data) {
			#if defined(ENABLE_SDCARD)
				SDCard::add_data(data);
			#else
				if (last_data != nullptr) {
					std::lock_guard<std::mutex> lock(mutex);
					filled = true;
					std::memcpy(last_data, data, Data::total_size);
				}
			#endif
		}

		/*
		Read a data record stored by add_data().
		*/
		static bool read_data(class Data *const data) {
			#if defined(ENABLE_SDCARD)
				return SDCard::read_data(data);
			#else
				std::lock_guard<std::mutex> lock(mutex);
				if (!filled || last_data == nullptr) return false;
				std::memcpy(data, last_data, Data::total_size);
				return true;
			#endif
		}

		/*
		Make the next read_data() to read the next data record.
		*/
		static void next_data(void) {
			#if defined(ENABLE_SDCARD)
				SDCard::next_data();
			#else
				std::lock_guard<std::mutex> lock(mutex);
				filled = false;
			#endif
		}

		/*
		Send a data record to upper stream.
		For gateway, the data is directly uploaded to the data server through
		Wi-Fi and internet.
		For non-gateway, the data is sent to gateway through LoRa.
		*/
		static void send_data(class Data const *data) {
			if (Variable::enable_gateway) {
				struct WIFI::upload__result const upload_result =
					WIFI::upload(Variable::device_id, ++current_serial, data);
				if (upload_result.upload_success) {
					send_success.store(true);
					if (Variable::enable_measure)
						next_data();
					if (upload_result.update_configuration)
						upload_result.configuration.apply();
					#if defined(DASHBOARD_INTERVAL) && DASHBOARD_INTERVAL > 0
						OLED_LOCK(oled_lock);
						OLED::draw_received();
					#endif
				}
				else {
					COM_LOCK(com_lock);
					COM::print("HTTP unable to send data: time=");
					COM::println(data->get_time()->to_UTC_string());
				}
			}
			else {
				for (unsigned int t = 0;;) {
					LORA::Send::SEND(++current_serial, data);
					Schedule::idle(&alarm, ACK_TIMEOUT);
					if (acked_serial.load() == current_serial.load()) {
						send_success.store(true);
						LORA::confirm_receiver();
						next_data();
						break;
					}
					{
						DEBUG_LOCK(debug_lock);
						Debug::print("DEBUG: DAEMON::Push::send_data t=");
						Debug::println(t);
					}
					if (t >= RESEND_TIMES) {
						LORA::next_receiver();
						break;
					}
					Millisecond const variation = rand_int<Millisecond>() % ACK_TIMEOUT;
					Schedule::sleep(&alarm, SEND_INTERVAL + variation);
					++t;
				}
			}
		}

		/*
		Called when the data sevrer confirmed a data record is received.
		*/
		void ack(SerialNumber const serial) {
			acked_serial.store(serial);
			OLED_LOCK(oled_lock);
			OLED::draw_received();
		}

		[[noreturn]]
		void loop(void) {
			Schedule::add_timer(&alarm, "DAEMON::Push");
			Schedule::sleep(&alarm, START_DELAY);
			for (;;)
				try {
					//	{
					//		DEBUG_LOCK(debug_lock);
					//		Debug::println("DEBUG: DAEMON::Push loop");
					//	}
					char memory[Data::total_size];
					class Data *const data = reinterpret_cast<class Data *>(memory);
					if (read_data(data)) {
						send_success.store(false);
						send_data(data);
						{
							DEBUG_LOCK(debug_lock);
							Debug::print("DEBUG: DAEMON::Push::loop send_success=");
							Debug::println((int)send_success.load());
						}
						#if defined(SEND_IDLE_INTERVAL) && SEND_IDLE_INTERVAL > SEND_INTERVAL
							if (!send_success.load())
								Schedule::sleep(&alarm, SEND_IDLE_INTERVAL);
							else
						#endif
								Schedule::sleep(&alarm, SEND_INTERVAL);
					}
					else {
						#if defined(ENABLE_SDCARD)
							Schedule::sleep(&alarm, Variable::measure_interval);
						#else
							Schedule::sleep(&alarm, SEND_INTERVAL);
						#endif
					}
				}
				catch (...) {
					COM::println("ERROR: DAEMON::Push::loop exception thrown");
				}
		}
	}

	/*
	Clean up old data from the SD card.
	*/
	namespace CleanLog {
		static struct Alarm alarm;

		void loop(void) {
			Schedule::add_timer(&alarm, "DAEMON::CleanLog");
			#if defined(CLEANLOG_INTERVAL)
				for (;;)
					try {
						//	{
						//		DEBUG_LOCK(debug_lock);
						//		Debug::println("DEBUG: DAEMON::CleanLog loop");
						//	}
						Schedule::sleep(&alarm, CLEANLOG_INTERVAL);
						SDCard::clean_up();
					}
					catch (...) {
						COM::println("ERROR: DAEMON::CleanData::loop exception thrown");
					}
			#endif
		}
	}

	/*
	Update the OLED display.
	*/
	namespace Dashboard {
		static struct Alarm alarm;
		static class Data *data = nullptr;

		static void show(void) {
			OLED_LOCK(oled_lock);
			OLED::clear();
			OLED::print("Dev");
			#if !defined(LARGE_FONT)
				OLED::print(' ');
			#elif defined(OLED_HORIZONAL)
			#endif
			data->dashboard();
			if (Push::send_success.load())
				OLED::draw_received();
			OLED::display();
		}

		void loop(void) {
			#if defined(DASHBOARD_INTERVAL) && DASHBOARD_INTERVAL > 0
				char memory[Data::total_size];
				data = reinterpret_cast<class Data *>(memory);
				Schedule::add_timer(&alarm, "DAEMON::Dashboard");
				Schedule::sleep(&alarm, Variable::measure_interval + DASHBOARD_INTERVAL + START_DELAY);
				#if defined(LARGE_FONT)
					OLED::large_font();
				#endif
				for (;;)
					try {
						//	{
						//		DEBUG_LOCK(debug_lock);
						//		Debug::println("DEBUG: DAEMON::Dashboard loop");
						//	}
						if (OLED::check_switch()) {
							show();
							Schedule::sleep(&alarm, DASHBOARD_INTERVAL);
						}
						else {
							Schedule::sleep(&alarm, DASHBOARD_SLEEP_INTERVAL);
						}
					}
					catch (...) {
						COM_LOCK(com_lock);
						COM::println("ERROR: DAEMON::Dashboard::loop exception thrown");
					}
			#else
				COM_LOCK(com_lock);
				Display::println("ERROR: DAEMON::Dashboard::loop is executed");
			#endif
		}
	}

	/*
	Measure data from sensor.
	*/
	namespace Measure {
		static struct Alarm alarm;

		static void print_data(class Data const *const data) {
			if (OLED::check_switch()) {
				OLED_LOCK(oled_lock);
				OLED::clear();
				Display::print("Device ");
				Display::println(Variable::device_id);
				data->println();
				OLED::display();
			}
		}

		[[noreturn]]
		void loop(void) {
			char memory[Data::total_size];
			class Data *const data = reinterpret_cast<class Data *>(memory);
			Schedule::add_timer(&alarm, "DAEMON::Measure");
			Schedule::sleep(&alarm, START_DELAY);
			for (;;)
				try {
					//	{
					//		DEBUG_LOCK(debug_lock);
					//		Debug::println("DEBUG: DAEMON::Measure loop");
					//	}
					if (Sensor::measure(data)) {
						//	#if defined(ENABLE_COM_OUTPUT)
						//		{
						//			OLED_LOCK(oled_lock);
						//			data->writeln(&Serial);
						//		}
						//	#endif
						#if defined(DASHBOARD_INTERVAL) && DASHBOARD_INTERVAL > 0
							if (Dashboard::data != nullptr)
								std::memcpy(Dashboard::data, data, Data::total_size);
						#else
							print_data(data);
						#endif
						Push::add_data(data);
					}
					else
						COM::println("Failed to measure");
					Push::wake();
					Schedule::sleep(&alarm, Variable::measure_interval);
				}
				catch (...) {
					COM::println("ERROR: DAEMON::Measure::loop exception thrown");
				}
		}
	}

	/*
	Run all daemons in system threads.
	*/
	void run(void) {
		esp_pthread_cfg = esp_pthread_get_default_config();
		esp_pthread_cfg.stack_size = 4096;
		esp_pthread_cfg.inherit_cfg = true;

		esp_pthread_set_cfg(&esp_pthread_cfg);
		std::thread(LoRa::loop).detach();

		if (Variable::enable_gateway) {
			esp_pthread_set_cfg(&esp_pthread_cfg);
			std::thread(Time::loop).detach();
		}
		else {
			esp_pthread_set_cfg(&esp_pthread_cfg);
			std::thread(AskTime::loop).detach();
		}

		if (Variable::enable_measure) {
			esp_pthread_set_cfg(&esp_pthread_cfg);
			std::thread(Push::loop).detach();
			#if defined(DASHBOARD_INTERVAL) && DASHBOARD_INTERVAL > 0
				esp_pthread_set_cfg(&esp_pthread_cfg);
				std::thread(Dashboard::loop).detach();
			#endif
			esp_pthread_set_cfg(&esp_pthread_cfg);
			std::thread(Measure::loop).detach();
			#if defined(ENABLE_SDCARD)
				esp_pthread_set_cfg(&esp_pthread_cfg);
				std::thread(CleanLog::loop).detach();
			#endif
		}

		/* Run scheduler */
		esp_pthread_set_cfg(&esp_pthread_cfg);
		std::thread(Schedule::loop).detach();
	}

	/*
	Initialize all daemons.
	*/
	bool initialize(void) {
		if (!Push::initialize()) return false;
		return true;
	}
}

/* ************************************************************************** */
