#ifndef MCPSTDIO_H
#define MCPSTDIO_H

#include <string>

/// \file
/// The start of `QEGTRAIN --mcp`: the streams, signals and event loop around the server.

/// Takes standard output for the messages of the protocol and returns its new descriptor, or -1 when the process has no standard
/// input or output. What the process prints on standard output after the call goes to standard error. To be called before the
/// application object is made, because the files that it opens take the numbers of the streams that are missing.
int takeMcpStream();

/// Serves the Model Context Protocol on standard input and stream, the descriptor of takeMcpStream(), to one client, until the input
/// ends or, on macOS and Linux, SIGINT or SIGTERM arrives. Then it ends the runs that go on, also when calls still wait or the client
/// does not read its answers. folder is the work folder, with the copies of cases in cases and the runs in runs; it is made when it
/// is missing. Needs the application object and runs its event loop. Returns why it cannot serve, or an empty text when the client
/// has ended it. To be called once, just before the process ends: a thread that waits for the client can be left behind.
std::string serveMcp(int stream, const std::string& folder);

#endif // MCPSTDIO_H
