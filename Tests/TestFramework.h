#pragma once
// A tiny test framework, so the tests don't need any library.
//
//   TEST(Suite, Name) { ... }   defines a test. It registers itself, main() finds it.
//   CHECK(cond)                 records a failure if cond is false, and the test keeps going.
//   CHECK_EQ(a, b)              like CHECK(a == b), but prints both values when they differ.
//   REQUIRE(cond)               like CHECK, but stops this test right away if it fails.
//   WaitUntil(pred, timeout)    polls pred() until it's true or the timeout runs out.
//   Note("text")                prints an info line under the test's result.
//
// Threads make timing unpredictable, so tests never use a fixed "sleep then check".
// They wait for the thing they expect with WaitUntil, and fail only if it takes way too long.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace test {

	using namespace std::chrono_literals;

	struct TestCase
	{
		const char* suite;
		const char* name;
		void (*fn)();
	};

	inline std::vector<TestCase>& Registry()
	{
		static std::vector<TestCase> tests;
		return tests;
	}

	struct Registrar
	{
		Registrar(const char* suite, const char* name, void (*fn)()) { Registry().push_back({ suite, name, fn }); }
	};

	// Failures and notes of the test that's running right now.
	// Guarded by a mutex because a CHECK might run on another thread.
	inline std::mutex g_mtx;
	inline std::vector<std::string> g_failures;
	inline std::vector<std::string> g_notes;

	struct RequireFailed {};   // thrown by REQUIRE to leave the test

	inline void Fail(const char* file, int line, const std::string& what)
	{
		std::string f = file;
		auto slash = f.find_last_of("/\\");
		if (slash != std::string::npos) f = f.substr(slash + 1);

		std::lock_guard g(g_mtx);
		g_failures.push_back(f + ":" + std::to_string(line) + "  " + what);
	}

	inline void Note(const std::string& text)
	{
		std::lock_guard g(g_mtx);
		g_notes.push_back(text);
	}

	// Turns a value into text for CHECK_EQ messages.
	template<typename T>
	std::string Show(const T& v)
	{
		std::ostringstream os;
		if constexpr (std::is_same_v<T, bool>)
			os << (v ? "true" : "false");
		else if constexpr (std::is_unsigned_v<T> && sizeof(T) >= 4)
			os << v << " (0x" << std::hex << v << ")";   // bitmasks are easier to read in hex
		else if constexpr (std::is_arithmetic_v<T>)
			os << v;
		else if constexpr (requires { v.get(); })        // smart pointers
			os << (v ? "ptr " : "nullptr ") << static_cast<const void*>(v.get());
		else if constexpr (requires { os << v; })
			os << '"' << v << '"';
		else
			os << "<value>";
		return os.str();
	}

	template<typename Pred>
	bool WaitUntil(Pred pred, std::chrono::milliseconds timeout = 3000ms)
	{
		auto end = std::chrono::steady_clock::now() + timeout;
		while (!pred())
		{
			if (std::chrono::steady_clock::now() > end)
				return pred();
			std::this_thread::sleep_for(1ms);
		}
		return true;
	}
}

#define TEST(suite, name)                                                         \
	static void suite##_##name();                                                 \
	static ::test::Registrar suite##_##name##_registrar(#suite, #name, &suite##_##name); \
	static void suite##_##name()

#define CHECK(cond)                                                               \
	do { if (!(cond)) ::test::Fail(__FILE__, __LINE__, "CHECK(" #cond ") failed"); } while (0)

#define CHECK_EQ(a, b)                                                            \
	do {                                                                          \
		auto _va = (a); auto _vb = (b);                                           \
		if (!(_va == _vb))                                                        \
			::test::Fail(__FILE__, __LINE__, "CHECK_EQ(" #a ", " #b ") failed: got " \
				+ ::test::Show(_va) + ", expected " + ::test::Show(_vb));         \
	} while (0)

#define REQUIRE(cond)                                                             \
	do {                                                                          \
		if (!(cond)) {                                                            \
			::test::Fail(__FILE__, __LINE__, "REQUIRE(" #cond ") failed");        \
			throw ::test::RequireFailed{};                                        \
		}                                                                         \
	} while (0)
