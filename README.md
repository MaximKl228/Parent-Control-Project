# Project
so this project is a parent control software that at the end will contain in it self a few main parts and some pretty fitures.
the main modules:
Agent
Core
Router(for the child side, parent side and server)
the features:

Events:
so for the Event needs im using the condition variables jst some shit so i can throw an event for the threads an evnt for him to do his job as a fcking thread!!!
Event list:

---

# ThrdMng: the Thread Manager

Files: `Project/ThrdMng.h` (declarations + the `Submit`/`SubmitEvent` templates) and `Project/ThredMng.cpp` (everything else).
Namespace: `ThrdMng`. Needs **C++23** (`std::move_only_function`, `std::jthread`).

## The idea

The program has **one manager thread**, and it owns every other thread.

- Other code never creates, stops or touches worker threads directly. It *asks* the manager by calling a public function like `Submit` or `Stop`.
- Every public function turns its request into a small command (a lambda) and puts it into a queue (`_cmds`).
- The manager thread (`_worker`, running `Run()`) takes commands out of the queue one at a time and runs them.
- Only the manager thread edits the thread table (`_thrds`). The constructors are the one exception, and they run before `start()`.
- The manager lives for the whole program. It's the last thread to die: when it shuts down, it stops and joins all its child threads first.

Threads can also get an **Event**: an object with a set of bits that a thread can sleep on (`Wait`) until another thread fires one of them (`ThrowEvent`).

## How a call flows

```
caller thread                       manager thread (_worker)            child threads
─────────────                       ────────────────────────            ─────────────
mng.Submit("cam", fn, args)
  └─ Post(cmd) ──lock _lock──► _cmds ──_CV wakes──► Run()
                                                      pop cmd, unlock
                                                      cmd()
                                                        └─ _thrds.emplace("cam", jthread(task), event) ──► "cam" runs fn(args)

mng.ThrowEvent("cam", bits)
  └─ Post(cmd) ──────────────► _cmds ─────────────► cmd()
                                                        └─ event->_Signal(bits) ──────────────────────► Wait() wakes up
```

## Quick example

```cpp
#include "ThrdMng.h"

void CameraLoop(std::stop_token st, int fps)   // takes a stop_token first, so the manager passes one
{
    while (!st.stop_requested()) { /* ... */ }
}

void Ping(int times) { /* ... */ }               // no stop_token, called as Ping(times)

int main()
{
    ThrdMng::ThreadMng mng("root", std::jthread{}, nullptr);
    mng.start();                                  // nothing runs until start() is called

    auto camEvent = std::make_shared<ThrdMng::Event>("cam", false);
    mng.SubmitEvent("cam", camEvent, CameraLoop, 30);   // thread with an Event
    mng.Submit("ping", Ping, 3);                         // thread without an Event

    mng.ThrowEvent("cam", ThrdMng::_FIRED);       // fire bit 0 on "cam"'s Event

    std::atomic<bool> ready = false;
    std::shared_ptr<ThrdMng::Event> ev;
    mng.GetEvent("cam", ready, ev);
    while (!ready) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    // ev now holds "cam"'s Event (or nullptr if there's no thread called "cam")

    mng.Stop("ping");                             // stop + join "ping"
}                                                 // ~ThreadMng stops and joins everything
```

---

## `class ThreadMng`

Not copyable, not movable.

### Types

| Name | Definition | Meaning |
|---|---|---|
| `ThrdEntry` | `std::pair<std::jthread, std::shared_ptr<Event>>` | One row of the thread table: the thread and its Event. The Event can be `nullptr`. |

### Fields (all private)

| Field | Type | What it holds | Who touches it |
|---|---|---|---|
| `_lock` | `std::mutex` | Guards `_cmds`. The constructors also hold it while they insert into `_thrds`. | callers (in `Post`) and the manager (in `Run`) |
| `c_EVNTName` | `std::vector<std::string>` | Reserved for event names. Not used yet. | nobody |
| `_thrds` | `std::unordered_map<std::string, ThrdEntry>` | Every child thread by name, with its `jthread` and its Event. | the manager thread only (and the constructors before `start()`) |
| `_CV` | `std::condition_variable_any` | Wakes `Run()` when a command arrives or a stop is requested. | callers notify it, the manager waits on it |
| `_cmds` | `std::queue<std::move_only_function<void()>>` | Commands waiting for the manager. Each one is a lambda made by a public function. | callers push, the manager pops (both under `_lock`) |
| `_worker` | `std::jthread` | The manager thread itself. Declared **last** on purpose: members are destroyed in reverse order, so it's stopped and joined **before** `_cmds`, `_CV` and `_thrds` are destroyed. | created by `start()` |

### Constructors / destructor

| Function | What it does |
|---|---|
| `ThreadMng(std::string&& name, std::jthread thread, std::shared_ptr<Event> event)` | Puts a first thread into `_thrds` under `name`. Doesn't start the manager. Call `start()` for that. |
| `ThreadMng(std::string&& name, ThrdEntry&& pair)` | Same, but takes an already-made `ThrdEntry` pair. |
| `~ThreadMng() = default` | Destroys `_worker` first: requests stop and joins it. `Run()` sees the stop, leaves its loop and calls `_thrds.clear()`, which destroys every child `jthread` (stop request + join). |
| copy / move constructor and assignment | All `= delete`. There is exactly one manager, and it can't be copied or moved. |

### Public functions

Everything below except `start()` runs in two halves. The **caller thread** builds a command and `Post`s it, and returns right away. The **manager thread** runs the command later. So these functions never block, and their effect happens *after* they return.

| Function | What the manager thread does |
|---|---|
| `void start()` | *(runs on the caller, no Post)* Creates `_worker` running `Run()`. Until this is called, commands just pile up in `_cmds`. |
| `template<F, Args...> void Submit(std::string name, F&& fn, Args&&... args)` | Same as `SubmitEvent(name, nullptr, fn, args...)`: starts a thread **without** an Event. |
| `template<F, Args...> void SubmitEvent(std::string name, std::shared_ptr<Event> evnt, F&& fn, Args&&... args)` | Starts a new `jthread` running `fn(args...)` and stores it in `_thrds` as `name`, together with `evnt`. `fn` can be a free function, a member function (pass the object pointer as the first arg), a lambda or a functor. If `fn` can be called with a `std::stop_token` first, it gets the thread's stop token; otherwise it's called with just `args...`. The arguments are copied/moved into the thread. |
| `void Stop(std::string name)` | Erases `name` from `_thrds`. The `jthread` destructor requests stop and **joins**, so the manager waits until that thread has finished. |
| `void _DTCH(std::string name)` | Moves the `jthread` out of the entry and **detaches** it. The entry stays in `_thrds` with an empty `jthread` (and its Event). Does nothing if `name` isn't found. |
| `void ThrowEvent(std::string target, uint32_t mask)` | Finds `target` and calls `_Signal(mask)` on its Event. Does nothing if the thread isn't found or has no Event. |
| `void GetEvent(std::string name, std::atomic<bool>& flag, std::shared_ptr<Event>& ev)` | Writes `name`'s Event into `ev` (or `nullptr` if not found), **then** sets `flag = true`. The caller waits for `flag` before reading `ev`. `flag` and `ev` must stay alive until then. |
| `void _ResetManual(std::string name, uint32_t bitToReset)` | Calls `_manualReset(bitToReset)` on `name`'s Event. Does nothing if not found or no Event. Marked **unused** for now. |

### Private functions

| Function | Runs on | What it does |
|---|---|---|
| `void Post(std::move_only_function<void()> cmd)` | caller | Locks `_lock`, pushes `cmd` into `_cmds`, unlocks, then `_CV.notify_one()` to wake the manager. |
| `void Run(std::stop_token ST)` | manager | The manager's main loop: wait on `_CV` until there's a command or a stop request → pop one command → unlock → run it → repeat. On stop it leaves the loop and calls `_thrds.clear()`. |

---

## `class Event`

A set of up to 32 event bits (`uint32_t`) that a thread can sleep on. Each bit is one kind of event. The bits are named in `enum BitMask`.

### `enum BitMask : uint32_t`

| Name | Value | Meaning |
|---|---|---|
| `_FIRED` | `1u << 0` | The first event bit. The rest of the list is still TODO. |

### Fields (all private)

| Field | Type | What it holds |
|---|---|---|
| `_name` | `std::string` | The event's name. |
| `_mtx` | `std::mutex` | Guards `_calledEvents` and `_manualEvents`. |
| `_CV` | `std::condition_variable_any` | The thread inside `Wait()` sleeps on it; `_Signal()` wakes it. |
| `_calledEvents` | `uint32_t`, starts `0` | Which bits have **fired**. `_Signal` turns bits on; `Wait` turns some off again. |
| `_manualEvents` | `uint32_t`, starts `0` | Which bits are **manual**. A manual bit isn't cleared from `_calledEvents` when a `Wait` sees it. |

### Functions

| Function | Locks | What it does |
|---|---|---|
| `explicit Event(const std::string& name, bool o_nt_ALL)` | — | Stores `name`. `o_nt_ALL` isn't used yet. |
| `void _SetManual(uint32_t bits)` | `_mtx` | `_manualEvents \|= bits`. Marks those bits as manual. |
| `void _Signal(uint32_t bits)` | `_mtx` | `_calledEvents \|= bits`, unlocks, then `_CV.notify_one()`. Called by the manager from `ThrowEvent`. |
| `void _manualReset(uint32_t bits)` | none | `_manualEvents &= ~bits`. Un-marks those bits as manual. Called by the manager from `_ResetManual`. |
| `uint32_t Wait(uint32_t mask, std::stop_token st)` | `_mtx` | Called by the thread that owns the Event. Sleeps on `_CV` until `(_calledEvents \| _manualEvents) != 0` or `st` is stopped. On stop it returns `0`. Otherwise: `firedNonManual = _calledEvents & mask`, clears the non-manual ones of those bits from `_calledEvents`, and returns `_manualEvents \| firedNonManual`. |

---

## Lifetime

1. **Construct:** the constructor puts the first thread into `_thrds`.
2. **`start()`:** `_worker` starts running `Run()` and works through `_cmds`.
3. **Run:** callers `Submit`, `ThrowEvent`, `Stop`… Each call becomes a command in the queue.
4. **Destroy:** `~ThreadMng` stops `_worker`. `Run()` leaves its loop. **Commands still in the queue are dropped**, not run.
5. **Children end:** `_thrds.clear()` stops and joins every child thread, then `_worker` finishes and is joined. The manager is the last thread to end.

## Current state / TODO

- Logging is still TODO everywhere (`//TODO: Logging` / `//TODO: Logger`).
- The event list in `BitMask` only has `_FIRED`.
- `c_EVNTName` and `Event`'s `o_nt_ALL` parameter aren't used yet.
- `_ResetManual` is unused. `_manualReset` changes `_manualEvents` without locking `_mtx`.
- `Wait`'s wake-up condition doesn't look at `mask`, so any fired bit wakes it, and any manual bit keeps it from sleeping. It's still being worked on.
- If `start()` is never called, nothing ever runs, and a `GetEvent` polling loop waits forever.
