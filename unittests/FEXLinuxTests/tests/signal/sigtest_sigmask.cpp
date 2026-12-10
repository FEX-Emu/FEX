#include <catch2/catch_test_macros.hpp>

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>
#include <unistd.h>

volatile bool loop = false;
volatile bool inhandler = false;
volatile bool frame_correct = false;

#define SIGN SIGTSTP

void sig_handler(int signum, siginfo_t* info, void* context) {
  loop = false;
  printf("Inside handler function\n");
  if (inhandler) {
    printf("Signal reentering bug\n");
    exit(-1);
  }
  inhandler = true;
  raise(signum);

  auto uctx = (ucontext_t*)context;
  // Check that sigmask was propagated correctly
  const bool has_blocked_signal = sigismember(&uctx->uc_sigmask, SIGUSR1) == 1;
  const bool has_handler_signal = sigismember(&uctx->uc_sigmask, signum) == 1;
  frame_correct = has_blocked_signal && !has_handler_signal;
  sigfillset(&uctx->uc_sigmask);
}

TEST_CASE("Signals: sigmask") {
  struct sigaction act = {0};

  act.sa_flags = SA_SIGINFO;
  act.sa_sigaction = &sig_handler;
  REQUIRE(sigaction(SIGN, &act, NULL) == 0);

  // Block a signal so we can check in the signal handler that the mask is correct
  sigset_t blocked;
  sigemptyset(&blocked);
  sigaddset(&blocked, SIGUSR1);
  REQUIRE(sigprocmask(SIG_BLOCK, &blocked, NULL) == 0);

  loop = true;
  while (loop) {
    printf("Inside main loop, raising signal\n");
    raise(SIGN);

    // Ensure the signal got indeed raised
    REQUIRE_FALSE(loop);
  }
  CHECK(frame_correct);

  // Check that the signal mask is correct after the handler returns
  sigset_t current;
  sigprocmask(0, NULL, &current);
  CHECK(sigismember(&current, SIGN) == 1);
  CHECK(sigismember(&current, SIGKILL) == 0);
  CHECK(sigismember(&current, SIGSTOP) == 0);
}
