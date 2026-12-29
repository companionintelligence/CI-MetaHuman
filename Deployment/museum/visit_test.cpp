// Host-only test. This is the same class the Shipping game owns on its game thread.
#include "JuneMuseumVisit.h"
#include <cassert>

using namespace JuneVisit;
int main()
{
    for (int room = 0; room < 4; ++room)
    {
        Session s;
        s.Enter(room);
        int n = 0;
        auto request = [&](Op op) {
            ++n;
            return Command{op, room, s.Visit, s.Revision, n, n};
        };
        auto run = [&](Op op) { return s.Perform(request(op), true); };
        auto result = [&](Command cmd) {
            cmd.Action = Op::Result;
            return s.Perform(cmd, true);
        };

        assert(run(Op::Show).Reason == Why::Absent);
        assert(s.Perform(request(Op::Invite), false).Reason == Why::Unavailable);
        auto old = request(Op::Show);
        assert(run(Op::Invite).Outcome == State::Completed && s.Invited);
        assert(s.Perform(old, true).Reason == Why::Stale);
        auto show = request(Op::Show);
        assert(s.Perform(show, true).Outcome == State::Approaching);
        assert(s.Perform(show, true).Outcome == State::Approaching);
        auto conflict = show;
        ++conflict.Turn;
        assert(s.Perform(conflict, true).Reason == Why::Conflict);
        for (int i=0; i<135; ++i) assert(run(Op::Show).Reason == Why::Busy);
        assert(result(show).Outcome == State::Approaching);
        auto stop = request(Op::Stop);
        --stop.Revision;
        assert(s.Perform(stop, true).Outcome == State::Completed);
        assert(result(show).Outcome == State::Cancelled);
        s.Contact(s.Visit, show.Request, true, true, true);
        assert(!s.Running && run(Op::Ask).Evidence == Fact::DidNotSee);

        auto moved = run(Op::Show);
        s.Contact(s.Visit, moved.Input.Request, false, true, true);
        assert(result(moved.Input).Reason == Why::Changed);
        auto blocked = run(Op::Show);
        s.Contact(s.Visit, blocked.Input.Request, true, false, true);
        assert(result(blocked.Input).Reason == Why::Blocked);
        assert(!s.Running && run(Op::Ask).Evidence == Fact::DidNotSee);
        auto departed = run(Op::Show);
        run(Op::Dismiss);
        assert(result(departed.Input).Outcome == State::Cancelled);
        run(Op::Invite);
        auto started = run(Op::Show);
        s.Contact(s.Visit, started.Input.Request, true, true, true);
        run(Op::Stop);
        assert(s.Running && s.Perform(started.Input, true).Evidence == Fact::Started);
        assert(run(Op::Show).Evidence == Fact::AlreadyRunning);
        run(Op::Dismiss);
        assert(run(Op::Ask).Reason == Why::Absent);
        run(Op::Invite);
        assert(run(Op::Ask).Evidence == Fact::Saw);

        s.Enter(room);
        assert(result(started.Input).Reason == Why::Stale);
        run(Op::Invite);
        auto hidden = run(Op::Show);
        s.Contact(s.Visit, hidden.Input.Request, true, true, false);
        assert(s.Running && run(Op::Ask).Evidence == Fact::DidNotSee);
        s.Enter(room);
        run(Op::Invite);
        auto stale = run(Op::Show);
        s.Enter(room);
        s.Contact(stale.Input.Visit, stale.Input.Request, true, true, true);
        assert(!s.Running && !s.Invited);
    }
}
