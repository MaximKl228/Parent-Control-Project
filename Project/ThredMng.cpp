#include "ThrdMng.h"

namespace ThrdMng {


	// ============================ Event ============================

	//TODO: add the defenitinos for the new struct
	ThrdMng::_cmdAndTimesCalled::_cmdAndTimesCalled(bool isManual, std::move_only_function<void()> cmd)
		: _cmd(std::move(cmd)), _isManul(isManual)
	{

	}

	void _calledEvents::callEvnt(uint32_t calledBit, bool isManual)
	{
		auto it = this->_calls.find(calledBit);
		if (it == this->_calls.end())
		{
			if (isManual)
			{
				
				auto it2 = this->_Fncs.find(calledBit);
				_cmdAndTimesCalled _temp(isManual, std::move(it2->second));
				_temp._Mtimes++;
				this->_calls.emplace(std::move(calledBit), std::move(_temp));
				this->_calledManual++;

				
			}
			else
			{
				auto it2 = this->_Fncs.find(calledBit);
				_cmdAndTimesCalled _temp(isManual, std::move(it2->second));
				_temp._Atimes++;
				this->_calls.emplace(std::move(calledBit), std::move(_temp));
				this->_calledAuto++;
			}
		}
		else
		{
			if (!isManual)
			{
				it->second._Atimes++;
				this->_calledAuto++;
			}
			else
			{
				//TODO: i'll mayybeee do that in the future cuz i don't think i need that rn now
				it->second._Mtimes++;
				this->_calledManual++;
			}
		}
	}
	void _calledEvents::endEvnt(uint32_t calledBit, bool isManual)
	{
		auto it = this->_calls.find(calledBit);
		if (it != this->_calls.end())
		{
			if (!isManual)
			{

				it->second._Atimes--;
				this->_calledAuto--;
				if (it->second._Atimes == 0 && it->second._Mtimes == 0)
				{
					auto fncHld = this->_Fncs.find(calledBit);

					fncHld->second = std::move(it->second._cmd);

					this->_calls.erase(calledBit);
				}
			}
			else
			{
				it->second._Mtimes--;
				this->_calledManual--;
				if (it->second._Mtimes == 0 && it->second._Atimes == 0)
				{
					auto fncHld = this->_Fncs.find(calledBit);

					fncHld->second = std::move(it->second._cmd);

					this->_calls.erase(calledBit);
				}
			}
		}
		else
		{
			//TODO: Logging, the evnet wasn't there
		}
	}


	void Event::_SetManual(uint32_t bits) 
	{
		std::lock_guard g(_mtx); 
		_called->callEvnt(bits, true);
	}

	void Event::_Signal(uint32_t bits)
	{
		{  _called->callEvnt(bits, false); }
		_CV.notify_one();
		//TODO:Loggign
	}

	void Event::_manualReset(uint32_t bits)
	{
		std::lock_guard g(_mtx);
		_called->endEvnt(bits, true);
	}

	uint32_t Event::Wait(uint32_t mask, std::stop_token _ST)
	{
		std::unique_lock l(_mtx);
		if (!_CV.wait(l, _ST, [&] {return ( (_called->_calledAuto | _called->_calledManual) & mask) != 0;}) || _ST.stop_requested()) // TODO: fix this fcking predicate
			return 0u;
		// TODO: Replace this shit and fix the fcking function
		
		return;
	}


	// ========================== ThreadMng ==========================

	ThreadMng::ThreadMng() { this->start(); }

	void ThreadMng::Post(std::move_only_function<void()> cmd)
	{
		{ std::lock_guard g(_lock); _cmds.push(std::move(cmd)); }
		_CV.notify_one();
	}

	void ThreadMng::Run(std::stop_token ST)
	{
		while (true)
		{
			std::move_only_function<void()> cmd;
			{
				std::unique_lock _l(_lock);
				if (!_CV.wait(_l, ST, [&] {return !_cmds.empty();}) || ST.stop_requested())
				{
					break;
				}
				cmd = std::move(_cmds.front());
				_cmds.pop();
			}
			cmd();
			//TODO: Logger
		}
		_thrds.clear();
	}

	void ThreadMng::start()
	{
		_worker = std::jthread([this](std::stop_token st) {Run(st); });
	}

	//stop a thread
	void ThreadMng::Stop(std::string name)
	{
		Post([this, name = std::move(name)]()
			{
				_thrds.erase(name);
			});
	}

	void ThreadMng::_DTCH(std::string name)
	{
		Post([this, name = std::move(name)]()
			{
				auto it = _thrds.find(name);
				if (it != _thrds.end())
				{
					auto w_thrd = std::move(it->second.first);
					w_thrd.detach();
					return true;
					//TODO:Logging
				}
				else
				{
					//TODO: Log here an exeption

					return false;
				}
			});
	}

	void ThreadMng::ThrowEvent(std::string target, uint32_t mask)
	{
		Post([this, target = std::move(target), mask]
			{
				// manager thread
				auto it = _thrds.find(target);
				if (it != _thrds.end() && it->second.second)
					it->second.second->_Signal(mask);
				//TODO: Logging (not found / no event)
			});
	}

	void ThreadMng::GetEvent(std::string _NAME, std::atomic<bool>& flag,std::shared_ptr<Event>& e_var)
	{
		Post([this, name = std::move(_NAME), &flag ,&e_var]()
			{
				auto it = _thrds.find(name);
				if (it == _thrds.end())
				{
					e_var = nullptr;
					flag = true;
					return;
				}
				//TODO: Logger
				e_var = it->second.second;
				flag = true;
			});
	}

	void ThreadMng::_ResetManual(std::string name, uint32_t bitToReset) // unused!!!
	{
		Post([this, name = std::move(name), bitToReset = std::move(bitToReset)]() 
			{
			auto it = _thrds.find(name);
			if (it == _thrds.end())
				//TODO: Logger
				return;
			if (it->second.second == nullptr)
				return;
			it->second.second->_manualReset(bitToReset);
			});
	}
	void ThreadMng::_SetManual(std::string name, uint32_t bitToSet)
	{
		Post
		([this, name = std::move(name), bitToSet = std::move(bitToSet)]()
			{
				auto it = _thrds.find(name);
				if (it == _thrds.end())
					//TODO: Logger
					return;
				if (it->second.second == nullptr)
					return;
				it->second.second->_SetManual(bitToSet);
			}
		);
	}
}
