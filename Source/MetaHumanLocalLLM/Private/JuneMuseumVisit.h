#pragma once
#include <cstdint>

// Pure, bounded state shared by the Linux gallery and host tests. One visit binds
// June, the room's single authored guest and the one operable machine in that
// room. Only the engine can report that the display changed at contact.
namespace JuneVisit
{
enum class Op : int32_t { Observe, Invite, Show, Ask, Dismiss, Stop, Result };
enum class State : int32_t { Unknown, Approaching, Completed, Cancelled, Refused, Failed };
enum class Why : int32_t { None, Stale, Busy, Absent, Unavailable, Blocked, Changed, Conflict, Interrupted };
enum class Fact : int32_t { None, Started, Saw, DidNotSee, AlreadyRunning };

struct Command
{
    Op Action{};
    int32_t Room = 0, Visit = 0, Revision = 0, Request = 0, Turn = 0;
    bool Same(const Command& Other) const
    {
        return Action == Other.Action && Room == Other.Room && Visit == Other.Visit &&
            Revision == Other.Revision && Request == Other.Request && Turn == Other.Turn;
    }
};

struct Receipt
{
    Command Input{};
    State Outcome{};
    Why Reason{};
    Fact Evidence{};
    bool Witnessed = false;
};

class Session
{
    Receipt History[128]{};
    int32_t Cursor = 0, Highest = 0;
    Receipt* InFlight = nullptr;
    bool Saw = false;

    Receipt* Find(int32_t Request)
    {
        if (Request > 0)
            for (auto& Item : History) if (Item.Input.Request == Request) return &Item;
        return nullptr;
    }

    void Changed()
    {
        Revision = Revision == INT32_MAX ? 1 : Revision + 1;
    }

public:
    int32_t Room = 0, Visit = 0, Revision = 0;
    bool Invited = false, Running = false, Directed = false;
    Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void Enter(int32_t Era)
    {
        Room = Era;
        Visit = Visit == INT32_MAX ? 1 : Visit + 1;
        Revision = 1;
        Invited = Running = Directed = Saw = false;
        InFlight = nullptr;
        Cursor = Highest = 0;
        for (auto& Item : History) Item = {};
    }

    int32_t Pending() const { return InFlight ? InFlight->Input.Request : 0; }

    void Interrupt()
    {
        if (!InFlight) return;
        InFlight->Outcome = State::Cancelled;
        InFlight->Reason = Why::Interrupted;
        InFlight = nullptr;
        Changed();
    }

    // A contact on an old route cannot settle a later walk.
    void Contact(int32_t VisitId, int32_t RequestId, bool SameTarget, bool Applied, bool Visible)
    {
        if (Visit != VisitId || !InFlight || Pending() != RequestId) return;
        if (!SameTarget || !Invited || !Applied)
        {
            InFlight->Outcome = State::Failed;
            InFlight->Reason = !SameTarget || !Invited ? Why::Changed : Why::Blocked;
        }
        else
        {
            Running = true;
            Saw = Visible;
            InFlight->Outcome = State::Completed;
            InFlight->Evidence = Fact::Started;
            InFlight->Witnessed = Visible;
        }
        InFlight = nullptr;
        Changed();
    }

    Receipt Perform(Command C, bool Ready)
    {
        if (C.Action == Op::Observe) return {C, State::Completed};
        if (C.Visit != Visit || C.Room != Room || C.Request <= 0)
            return {C, State::Refused, Why::Stale};
        if (auto* Hit = Find(C.Request))
        {
            if (C.Action == Op::Result || C.Same(Hit->Input)) return *Hit;
            return {C, State::Refused, Why::Conflict};
        }
        if (C.Action == Op::Result || C.Request <= Highest || C.Turn <= 0)
            return {C, State::Refused, Why::Stale};
        Highest = C.Request;
        if (&History[Cursor] == InFlight) Cursor = (Cursor + 1) % 128;
        auto& Item = History[Cursor];
        Cursor = (Cursor + 1) % 128;
        Item = {C, State::Completed};
        auto Refuse = [&](Why Reason)
        {
            Item.Outcome = State::Refused;
            Item.Reason = Reason;
            return Item;
        };
        if (C.Action == Op::Stop)
        {
            Interrupt();
            return Item;
        }
        if (C.Revision != Revision) return Refuse(Why::Stale);
        if (C.Action == Op::Dismiss)
        {
            Interrupt();
            Invited = false;
            Changed();
            return Item;
        }
        if (InFlight) return Refuse(Why::Busy);
        if (!Ready) return Refuse(Why::Unavailable);
        if (C.Action == Op::Invite)
        {
            Invited = Directed = true;
            Changed();
            return Item;
        }
        if (!Invited) return Refuse(Why::Absent);
        if (C.Action == Op::Ask)
        {
            Item.Evidence = Saw ? Fact::Saw : Fact::DidNotSee;
            Item.Witnessed = Saw;
            return Item;
        }
        if (C.Action != Op::Show) return Refuse(Why::Unavailable);
        if (Running)
        {
            Item.Evidence = Fact::AlreadyRunning;
            return Item;
        }
        InFlight = &Item;
        Item.Outcome = State::Approaching;
        Changed();
        return Item;
    }
};
}
