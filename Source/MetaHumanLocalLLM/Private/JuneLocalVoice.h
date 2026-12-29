#pragma once

// Linux Game only. Abstract Unix sockets have process lifetime and no
// filesystem entries. Both endpoints check SO_PEERCRED before exchanging
// anything. All processes with the renderer's effective UID must be trusted.
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "JuneMuseumVisit.h"

class FJuneLocalVoice final
{
public:
    enum class EMessage { None, Connected, Disconnected, Start, Stop, Audio, Room, Visit };
    FJuneLocalVoice() = default;
    FJuneLocalVoice(const FJuneLocalVoice&) = delete;
    FJuneLocalVoice& operator=(const FJuneLocalVoice&) = delete;
    ~FJuneLocalVoice()
    {
        Disconnect();
        if (Listener >= 0) ::close(Listener);
    }

    bool Open()
    {
        if (Listener >= 0) return false;
        Listener = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (Listener < 0) return false;
        sockaddr_un Address{};
        Address.sun_family = AF_UNIX;
        const int Length = std::snprintf(Address.sun_path + 1, sizeof(Address.sun_path) - 1,
            "june-voice-v2-%d", int(::getpid()));
        return Length > 0 && Length < int(sizeof(Address.sun_path) - 1) &&
            ::bind(Listener, reinterpret_cast<sockaddr*>(&Address), offsetof(sockaddr_un, sun_path) + 1 + Length) == 0 &&
            ::listen(Listener, 1) == 0;
    }

    // At most one packet per game tick. No waiting for a producer or space.
    EMessage Poll()
    {
        if (Peer < 0)
        {
            Peer = ::accept4(Listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (Peer < 0) return EMessage::None;
            ucred Identity{};
            socklen_t Length = sizeof(Identity);
            if (::getsockopt(Peer, SOL_SOCKET, SO_PEERCRED, &Identity, &Length) ||
                Length != sizeof(Identity) || Identity.uid != ::geteuid()) return Disconnect();
            return EMessage::Connected;
        }
        const auto Count = ::recv(Peer, Buffer, sizeof(Buffer), MSG_TRUNC);
        if (Count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            return EMessage::None;
        if (Count == 1 && Buffer[0] == 1) return EMessage::Start;
        if (Count == 1 && Buffer[0] == 2) return EMessage::Stop;
        if (Count == 1 && Buffer[0] >= 16 && Buffer[0] <= 19) return EMessage::Room;
        // Fixed-width little-endian records. No strings, paths or coordinates.
        if (Count == 20 && Buffer[0] == 32 && Buffer[1] <= 6 && Buffer[2] <= 3 && Buffer[3] == 0)
            return EMessage::Visit;
        if (Count < 3 || Count > int(sizeof(Buffer)) || Count % 2 == 0 || Buffer[0] != 4)
            return Disconnect();
        Payload = int(Count - 1);
        return EMessage::Audio;
    }

    JuneVisit::Command Command() const
    {
        int32_t Fields[4]{};
        std::memcpy(Fields, Buffer + 4, sizeof(Fields));
        return {JuneVisit::Op(Buffer[1]), Buffer[2], Fields[0], Fields[1], Fields[2], Fields[3]};
    }

    bool ReplyVisit(const JuneVisit::Session& Session, const JuneVisit::Receipt& Item)
    {
        const int32_t Values[] = { Session.Room, Session.Visit, Session.Revision, Session.Invited, Session.Running,
            Session.Pending(), Item.Input.Request, Item.Input.Turn, int32_t(Item.Outcome), int32_t(Item.Reason),
            int32_t(Item.Evidence), Item.Witnessed };
        if (::send(Peer, Values, sizeof(Values), MSG_NOSIGNAL) == sizeof(Values)) return true;
        Disconnect();
        return false;
    }

    const uint8_t* Data() const { return Buffer + 1; }
    int Room() const { return Buffer[0] - 16; }
    int Size() const { return Payload; }

    bool Reply(bool Accepted, int JawFrames, int Poses, int DistanceMm, bool Hair, int Era, int Style)
    {
        const int32_t State[] = { Accepted, JawFrames, Poses, DistanceMm, Hair, Era, Style };
        if (::send(Peer, State, sizeof(State), MSG_NOSIGNAL) == sizeof(State)) return true;
        Disconnect();
        return false;
    }

private:
    EMessage Disconnect()
    {
        if (Peer >= 0) ::close(Peer);
        Peer = -1;
        return EMessage::Disconnected;
    }

    int Listener = -1;
    int Peer = -1;
    int Payload = 0;
    uint8_t Buffer[60001];
};
