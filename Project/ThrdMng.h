#pragma once
// NOTE: don't include "Global Header.h" here - it already includes this file,
// so including it back creates a circular include. Pull in what we need directly.
#include <cstdint>
#include <string>
#include <memory>
#include <utility>
#include <type_traits>
#include <functional>   // std::invoke, std::move_only_function (C++23)
#include <thread>       // std::jthread
#include <stop_token>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <vector>
#include <unordered_map>
#include <atomic>
#include <concepts>

namespace ThrdMng {

	enum BitMask : uint32_t
	{
		//TODO: Write down all the events
		_FIRED = 1u << 0
	};

	struct _cmdAndTimesCalled
	{
		bool _isManul;
		uint32_t _Mtimes = 0;
		uint32_t _Atimes = 0;
		std::move_only_function<void()> _cmd;

		_cmdAndTimesCalled(bool isManual, std::move_only_function<void()> _cmd);
	};

	struct _calledEvents
	{
		uint32_t _calledAuto = 0;
		uint32_t _calledManual = 0;

		uint32_t _mask;

		std::unordered_map<uint32_t, _cmdAndTimesCalled> _calls;

		std::unordered_map<uint32_t, std::move_only_function<void()>> _Fncs;

		template<typename... Args>
		requires(std::convertible_to<Args, std::pair<ThrdMng::BitMask, std::move_only_function<void()>>> && ...)
		_calledEvents(uint32_t mask, Args... args)
			: _mask(mask)
		{
			(_Fncs.emplace(args.first, std::move(args.second)), ...);
		}
		
		void callEvnt(uint32_t calledBit, bool isManual);
		void endEvnt(uint32_t calledBit, bool isManual);

	};

	class Event
	{
	private:
		std::string _name;
		std::mutex _mtx;
		std::condition_variable_any _CV;
		

		std::unique_ptr<_calledEvents> _called;

	public:
		template<typename... Args>
		requires(std::convertible_to<Args, std::pair<ThrdMng::BitMask, std::move_only_function<void()>>> && ...)
		explicit Event(const std::string& name, uint32_t mask, Args... args)
			: _name(name)
		{
			(_called = std::make_unique<_calledEvents>(mask,std::move( args...)));

		}

		void _SetManual(uint32_t bits);
		void _Signal(uint32_t bits);
		void _manualReset(uint32_t bits);

		uint32_t Wait(uint32_t mask, std::stop_token _ST);
	};


	class ThreadMng
	{
	private:
		using ThrdEntry = std::pair<std::jthread, std::shared_ptr<Event>>;

		std::mutex _lock;
		std::vector<std::string> c_EVNTName;
		std::unordered_map<std::string, ThrdEntry> _thrds;

		std::condition_variable_any _CV;
		std::queue<std::move_only_function<void()>> _cmds;

		// declared LAST so it's destroyed FIRST (stop + join the manager thread
		// before the queue / thread map it uses get destroyed)
		std::jthread _worker;

		void Post(std::move_only_function<void()> cmd);
		void Run(std::stop_token ST);

	public:
		
		ThreadMng();

		//destructor
		~ThreadMng() = default;
		//no copying!!!!!
		ThreadMng(const ThreadMng& o) = delete;
		ThreadMng& operator=(const ThreadMng& o) = delete;
		//no moveeeeeee))))
		ThreadMng(ThreadMng&& o) noexcept = delete;
		ThreadMng& operator=(ThreadMng&& o) noexcept = delete;

		// templates MUST stay in the header (the compiler needs the body where they're used)
		template<typename F, typename... Args>
		void Submit(std::string name, F&& fn, Args&&... args)
		{
			SubmitEvent(std::move(name), nullptr, std::forward<F>(fn), std::forward<Args>(args)...);
		}

		template<typename F, typename... Args>
		void SubmitEvent(std::string name, std::shared_ptr<Event> evnt, F&& fn, Args&&... args)
		{
			auto task = [f = std::forward<F>(fn), ...a = std::forward<Args>(args)](std::stop_token st) mutable
				{
					// if the function wants a stop_token as its first arg, hand it one
					if constexpr (std::is_invocable_v<std::decay_t<F>&, std::stop_token, std::decay_t<Args>&...>)
						std::invoke(f, st, a...);
					else
						std::invoke(f, a...);
				};

			Post([this, name = std::move(name), evnt = std::move(evnt), task = std::move(task)]() mutable
				{
					_thrds.emplace(std::move(name), ThrdEntry(std::jthread(std::move(task)), std::move(evnt)));
					//TODO: Logging
				});
		}

		void start();

		//stop a thread
		void Stop(std::string name);
		void _DTCH(std::string name);

		//TODO: write the CV's, event logic and write down the event and thread logic in the README.md
		void ThrowEvent(std::string target, uint32_t mask);

		void GetEvent(std::string _NAME, std::atomic<bool>& flag, std::shared_ptr<Event>& rtrn);

		void _ResetManual(std::string name, uint32_t bitToReset);
		void _SetManual(std::string name, uint32_t bitToSet);

	};
}
