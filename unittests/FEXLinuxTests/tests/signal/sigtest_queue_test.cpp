#include <catch2/catch_test_macros.hpp>

#include <array>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct SignalResults {
  uint64_t FaultCount {};
  size_t si_ptr_check {};
};

bool Tracking {};
bool FiredBeforeTracking {};

static std::array<SignalResults, 64> SignalResults {};

void sig_handler(int signum, siginfo_t* info, void* context) {
  if (!Tracking) {
    FiredBeforeTracking = true;
  }

  auto& Results = SignalResults[signum - 1];
  ++Results.FaultCount;
  Results.si_ptr_check += reinterpret_cast<size_t>(info->si_ptr);
}

TEST_CASE("Signals: Queue Test") {
  sigset_t set {};
  sigfillset(&set);

  struct sigaction act = {};

  act.sa_flags = SA_SIGINFO;
  act.sa_sigaction = &sig_handler;
  act.sa_mask = set;
  for (size_t i = 0; i <= SIGRTMAX; ++i) {
    INFO("Signal: " << i);

    if (i == 0 || i == SIGKILL || i == SIGSTOP || i == 32 || i == 33) {
      // Skip signals not able to be controlled easily.
      // 0 - Not real
      // SIGKILL - Can't be stopped
      // SIGSTOP - Can't be caught
      // 32/33 - glibc uses (Could override, not worth in a test).
      continue;
    }

    REQUIRE(sigaction(i, &act, NULL) == 0);
  }

  // Block all signals.
  REQUIRE(sigprocmask(SIG_BLOCK, &set, &set) == 0);

  // Signal all the signals.
  for (size_t i = 0; i <= SIGRTMAX; ++i) {
    INFO("Signal: " << i);

    if (i == 0 || i == SIGKILL || i == SIGSTOP || i == 32 || i == 33) {
      continue;
    }

    for (size_t j = 0; j < 5; ++j) {
      sigval value;
      value.sival_ptr = reinterpret_cast<void*>(j);
      REQUIRE(sigqueue(::getpid(), i, value) == 0);
    }
  }

  Tracking = true;

  // Unblock all signals.
  REQUIRE(sigprocmask(SIG_SETMASK, &set, nullptr) == 0);

  REQUIRE(FiredBeforeTracking == false);

  // Ensure all values are matching expected results.
  for (size_t i = 1; i <= SIGRTMAX; ++i) {
    INFO("Signal: " << i);

    auto& Results = SignalResults[i - 1];
    if (i == SIGKILL || i == SIGSTOP || i == 32 || i == 33 || i == SIGCONT) {
      // SIGCONT doesn't get delivered.
      CHECK(Results.si_ptr_check == 0);
      CHECK(Results.FaultCount == 0);
      continue;
    }

    if (i < 32) {
      // Multiple non-RT signals queued will not fire multiple times.
      // Effectively losing signals.
      CHECK(Results.FaultCount == 1);
      CHECK(Results.si_ptr_check == 0);
    } else {
      // RT signals will queue multiple results.
      CHECK(Results.FaultCount == 5);
      CHECK(Results.si_ptr_check == 10);
    }
  }
}
