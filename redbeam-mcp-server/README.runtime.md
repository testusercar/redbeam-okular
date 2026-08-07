# Redbeam MCP Companion

This no-dependency MCP server connects local AI clients to the automation
bridge built into Redbeam Okular.

## Requirements

- Redbeam Okular must be running.
- Node.js 20 or newer must be installed.
- OCR and native-PDF geometry tools additionally require Python packages from
  `requirements-optional.txt`.

## Run

From the extracted Redbeam Okular folder:

```powershell
.\redbeam-mcp.cmd
```

Or from this runtime folder:

```powershell
node .\index.js
```

The desktop app creates a local bridge-discovery file for the current Windows
session. The MCP server reads it automatically.

MCP v2 exposes typed project queries for estimates, documents, search, scopes,
markups, calculations, tasks, reviews, artifacts, imports, activity, and jobs.
Its mutation tools create reviewable proposals only. Accept, Reject, Revise,
and final artifact Save As/export remain manual actions inside REDBEAM. Legacy
focused-document tools remain available for compatibility and are labelled as
direct v1 operations.

## Read-only smoke check

With a PDF open in Redbeam Okular:

```powershell
node .\smoke.js
```

The smoke check validates v2 capability negotiation and project targeting,
then waits for document hydration, lists legacy focused-document scopes, and
validates the shared all-page calculation contract. Test suites and the
mutating E2E harness are provided only in the separate source/developer archive.
