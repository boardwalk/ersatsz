#pragma once

namespace hostcheck {

// Clients on other machines, over a made-up network.
void check_transport();

// A host that sends few packets a second must not send ticks twice.
void check_slow_sending();

} // namespace hostcheck
