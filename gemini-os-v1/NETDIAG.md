# Network diagnostics

Run NETDIAG from the Gemini shell.

- NETDIAG status shows the interface configuration and Ethernet counters.
- NETDIAG ping 10.0.2.2 sends an IPv4 echo request with a three-second deadline.
- NETDIAG lookup example.com uses the kernel DNS resolver.

The SDK exposes status and ping through <gemini/netdiag.h>. Only one ping
can run at a time. Call gk_ping_cancel after reading a result or abandoning
a request. Ethernet TX counts frames submitted to the driver, and RX counts
frames accepted for the interface. Counters wrap at 32 bits.

HTTP uses elapsed kernel ticks for DNS retries and connection/receive idle
timeouts. Ping replies are matched by source, identifier and sequence.
The existing TCP retransmission logic already uses elapsed ticks.

Build with build.bat. For the automated QEMU network test, first build
NETDIAG.ELF, then run python tools/test_elf_permissions.py --network.
The test uses QEMU user networking to check a gateway reply and a timeout.
