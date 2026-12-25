#ifndef MCPTOOLS_H
#define MCPTOOLS_H

#include "app/mcp/McpServer.h"

#include <string>
#include <vector>

class McpCases;
class McpRuns;

/// \file
/// The tools of `QEGTRAIN --mcp`: their names, descriptions and arguments, and the functions of McpCases, McpRuns and McpResults.h
/// that they call. docs/guides/automation.md describes them for the user.

/// The tools in the order in which a client lists them. They use cases and runs, which have to outlive them.
std::vector<McpTool> mcpTools(const McpCases& cases, McpRuns& runs);

/// The text that tells a client how to use the tools together, the units and where the files are described.
std::string mcpInstructions();

#endif // MCPTOOLS_H
