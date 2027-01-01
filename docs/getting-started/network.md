# The network

PlasticFog's services talk over OpenDDS, an implementation of the Data
Distribution Service (DDS) standard. Before two services can exchange data they
must find each other, a step DDS calls discovery. This page says what one host
needs for that, which of the two forms of discovery suits which arrangement, and
what two hosts need of each other. The figures on it were measured on an earlier
build, as each says.

Nothing on the wire is authenticated. Run PlasticFog on a network you trust, and
give each [constellation](../glossary.md#constellation) a DDS domain of its own: two constellations on one domain
find each other and mix their runs. [Known issues](../known-issues.md#nothing-on-the-wire-is-authenticated) says more.

## The two forms of discovery

**The repository form.** A central process, the information repository of the
Data-Centric Publish-Subscribe (DCPS) layer (`DCPSInfoRepo`), introduces every process to the others. A command that names a
repository port, such as the `--inforepo-port 12540` of the
[first run](installation.md#startup-the-first-run), chooses this form, and the
[conductor](../glossary.md#conductor) starts the repository process first.

**The Real-Time Publish-Subscribe (RTPS) form.** Every process announces itself
to the others directly, over RTPS, the DDS standard's own wire protocol. With no
list of peers, the processes of one host find one another by multicast. With a
list, each process is told the addresses of the others (unicast), and each binds
to and advertises the address the list gives for its host. The list comes from a [host map](../glossary.md#host-map), a
file that gives each host its address, or from a [deployment
profile](../glossary.md#deployment-profile), a file that says which host runs
each service; the key `pf.transport.peers` names such a list as a file.

A [launcher](../glossary.md#launcher) decides the form this way: the key `pf.transport.discovery` when it is
set (`rtps` or `repository`); otherwise the repository form when a repository
port was named on its command line; otherwise `rtps`, the key's default. The
RTPS form is the one the DDS standard's security builds on.

**On one host, use the repository form,** as the pages' commands do. On an
earlier build, a tree of 97 services (an 8,192-device problem: the root, 32
coordinators, and 64 leaves) did not stand up on one host under the RTPS form
with multicast discovery, in 11 attempts. In 8 of them the last group of services
never registered within the 180 s the harness allows; in the other 3 the tree
stood up in 345 to 348 s, and the application then gave up when the
[Register](../glossary.md#the-register) did not answer it within 30 s. The same tree stood up on the same host in
the repository form in 14.8 s. One host under the RTPS form with a list of peers
was not tried at that size. On the same earlier build, the tree of 4,096
devices, 82 services (the overall-problem service, the root, and every
coordinator and leaf), stood up on one host under the RTPS form in about 50 s
with unicast peers, and in 152 to 155 s with multicast discovery (measured on
an earlier build).

**Across two hosts,** both forms stood up and answered on the earlier build, once
the hosts carried the names below. The RTPS form needs its list of peers there,
so that nothing rests on multicast crossing the network. The conductor starts a
service on another host only in the repository form; the measured two-host runs
under the RTPS form were started by the test harness with a host map
([Known issues](../known-issues.md#the-conductor-starts-no-remote-service-under-rtps)).

## Keep the services off Wi-Fi

A host with a wired address and a Wi-Fi address should run its services on the
wired one. Under a host map, a deployment profile, or a list of peers, every
process binds to and advertises the address given for its host: give the wired
address there. On the earlier build, one two-host stand-up under the RTPS form
failed when the processes' sends to one host's Wi-Fi address came back
unreachable; the records do not show why, and the run made again stood up.

A Wi-Fi address comes from the router and can change. A changed address is
unnamed in the hosts file, and its slow lookup comes back without a warning.
Reserve the address in the router, or name the new one when it changes.

## Names for every address of a host

OpenDDS looks up the name of every IPv4 address of its host when a process starts,
and an unnamed address can cost about 10 s at each start ([Known
issues](../known-issues.md#a-hosts-names);
[Installation and startup](installation.md#names-for-the-hosts-addresses) gives the one-host
check). The check below covers every address the host holds, including the ones
on the loopback interface:

```bash
for a in $(ip -4 -o addr show | awk '{print $4}' | cut -d/ -f1); do s=$(date +%s%N); n=$(getent hosts "$a" | awk '{print $2; exit}'); echo "$a ${n:-<no name>} $(( ($(date +%s%N) - s) / 1000000 )) ms"; done
```

One host needs each lookup to answer in a few milliseconds. Two hosts need more,
because of how the repository form carries its own bookkeeping: each process
advertises its host by the first dotted name it finds among the host's addresses
(a name such as `hosta-lan.localdomain`), and the repository's host connects to
every process by that name. The remedy has four parts, on each host:

1. **A dotted name first for the host's own wired and Wi-Fi addresses,** each on
   its own line in `/etc/hosts`, with the short name after it:
   `<wired address> <host>-lan.localdomain <host>-lan`.
2. **Names without a dot for the addresses on the loopback interface**:
   `127.0.0.1 localhost` and, under the Windows Subsystem for Linux 2 (WSL2), a
   dotless name for `10.255.255.254`, the
   address WSL2 adds there under mirrored networking. OpenDDS reads the loopback
   interface first, and a dotted name there would be advertised in place of the
   wired one, an address the other host cannot reach.
3. **The other host's dotted name,** for its wired address, first on its line. The
   two hosts' files then mirror each other.
4. **On WSL2, keep the file:** `generateHosts = false` under `[network]` in
   `/etc/wsl.conf`, or WSL2 writes `/etc/hosts` again at its next start.

The lines for one host, with its own names and addresses and the other host's:

```bash
printf '%s\n' '<this wired address> <this host>-lan.localdomain <this host>-lan' '<this Wi-Fi address> <this host>-wifi.localdomain <this host>-wifi' '<other wired address> <other host>-lan.localdomain <other host>-lan' '10.255.255.254 wsl-dns-tunnel' | sudo tee -a /etc/hosts
```

The last line is for WSL2 only. Then check, on each host, that every address
answers from the file with the name you gave it, and that the other host's dotted
name answers at once:

```bash
getent -s files hosts <other host>-lan.localdomain
```

What part 3 costs when it is missing was measured on the earlier build: with
parts 1 and 2 in place and part 3 not, 82 services across two hosts took 469.9 s
to stand up under the repository form, where they had taken 8.6 s, and the run
failed with 45 of the 64 leaves it asked for. The RTPS form was unaffected.

## What two hosts need of each other

Both hosts first complete the steps of
[Installation and startup](installation.md) at the same commit:
`build/pf_Launch --version` names the same commit on both. Then:

- **A fixed address each on a network both reach.** A wired network serves best.
- **The names above** on both hosts.
- **Each host's firewall admits the other host's processes over TCP.** Every port
  but the repository's is chosen when a process starts, so admit the other host's
  address rather than a list of ports.
- **Clocks in step**: `timedatectl` shows `System clock synchronized: yes`.
- **From the conductor's host, `ssh` to the other host without a prompt**, for a
  service the conductor starts there: `ssh -o BatchMode=yes <other host> hostname`
  answers. A command run this way does not read `~/.bashrc`, so the conductor's
  deployment profile names the environment script for that host.

Check the TCP path in both directions with netcat (`netcat-openbsd`): on one host
`timeout 20 nc -l 12472`, and from the other `nc -zv -w 5 <its address> 12472`,
which prints `succeeded`. Check with TCP rather than `ping`: a Windows host can
refuse `ping` while TCP serves.

### WSL2 hosts

On each Windows machine, turn on mirrored networking, so that Ubuntu answers on
the machine's own addresses. Put these lines in `C:\Users\<user>\.wslconfig`:

```ini
[wsl2]
networkingMode=mirrored

[experimental]
hostAddressLoopback=true
```

then run `wsl --shutdown` in PowerShell and start Ubuntu again;
`ip -4 -o addr show` lists the machine's Windows addresses. Give the wired adapter
a fixed address on the Windows side (PowerShell as Administrator; the adapter's
name as `Get-NetAdapter` shows it):

```powershell
New-NetIPAddress -InterfaceAlias "Ethernet" -IPAddress <this host's wired address> -PrefixLength 24
```

Admit the other host on the Windows side: the wired network made Private, the
Hyper-V firewall passing inbound connections into WSL2, and TCP admitted from the
wired subnet:

```powershell
Set-NetConnectionProfile -InterfaceAlias "Ethernet" -NetworkCategory Private
Set-NetFirewallHyperVVMSetting -Name '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -DefaultInboundAction Allow
New-NetFirewallHyperVRule -Name WSL-LAN-TCP -DisplayName 'WSL-LAN-TCP' -Direction Inbound -VMCreatorId '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -Protocol TCP -RemoteAddresses <wired subnet>/24 -Action Allow
```

For `ssh`, install the server on the other host (`sudo apt install -y openssh-server`)
and add a Hyper-V rule for TCP port 22 on its Windows side. Keep a terminal of
Ubuntu open on the other host while it serves, since WSL2 stops when none is, and
keep the machine awake.

The repository's install guide, `docs/design/install_from_scratch.md`, section
13, goes on from here: the runners' address options, the conductor's deployment
profile for two hosts, and what an operator sees when the wire between the hosts
goes.
