#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <sched.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef CLONE_PIDFD
#define CLONE_PIDFD 0x00001000
#endif

namespace {
struct CloneArgs {
  uint64_t flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls;
};

constexpr int CHILD_STATUS = 7;

long Clone(uint64_t Flags, int* PidFD) {
  const long Result = ::syscall(SYS_clone, Flags | CLONE_PIDFD | SIGCHLD, nullptr, PidFD, nullptr, nullptr);
  if (Result == 0) {
    _exit(CHILD_STATUS);
  }
  return Result;
}

long Clone3(uint64_t Flags, int* PidFD, pid_t* ParentTID) {
  CloneArgs Args {};
  Args.flags = Flags | CLONE_PIDFD;
  Args.pidfd = reinterpret_cast<uintptr_t>(PidFD);
  Args.parent_tid = reinterpret_cast<uintptr_t>(ParentTID);
  Args.exit_signal = SIGCHLD;
  const long Result = ::syscall(SYS_clone3, &Args, sizeof(Args));
  if (Result == 0) {
    _exit(CHILD_STATUS);
  }
  return Result;
}

// The pidfd must refer to the child: waiting on it returns that child's pid and status.
void CheckPidFD(long Child, int PidFD) {
  REQUIRE(Child > 0);
  REQUIRE(PidFD >= 0);

  siginfo_t Info {};
  int Result;
  do {
    Result = ::waitid(static_cast<idtype_t>(3 /* P_PIDFD */), PidFD, &Info, WEXITED);
  } while (Result == -1 && errno == EINTR);

  REQUIRE(Result == 0);
  CHECK(Info.si_pid == Child);
  CHECK(Info.si_status == CHILD_STATUS);
  ::close(PidFD);
}
} // namespace

TEST_CASE("clone - CLONE_PIDFD") {
  int PidFD = -1;
  const long Child = Clone(0, &PidFD);
  CheckPidFD(Child, PidFD);
}

TEST_CASE("clone - CLONE_PIDFD | CLONE_VFORK") {
  int PidFD = -1;
  const long Child = Clone(CLONE_VFORK, &PidFD);
  CheckPidFD(Child, PidFD);
}

TEST_CASE("clone3 - CLONE_PIDFD") {
  int PidFD = -1;
  const long Child = Clone3(0, &PidFD, nullptr);
  CheckPidFD(Child, PidFD);
}

TEST_CASE("clone3 - CLONE_PIDFD | CLONE_PARENT_SETTID") {
  int PidFD = -1;
  pid_t ParentTID = -1;
  const long Child = Clone3(CLONE_PARENT_SETTID, &PidFD, &ParentTID);
  CHECK(ParentTID == Child);
  CheckPidFD(Child, PidFD);
}
