# REDBEAM 44 Wall Street Read-Only Validation

Status: Complete for product and architecture fit; implementation and quantity accuracy remain untested  
Project inspected: `C:\Users\aaron\Maxxit Group\MAXXiT Systems Team Site - Ramp\44 Wall Street`  
Prepared: July 31, 2026

## 1. Verdict

44 Wall Street is a strong real-project validation of the approved REDBEAM operating model.

The project confirms that REDBEAM should remain:

- an ordinary-folder project workspace;
- centered on the Okular PDF canvas;
- project-wide for scopes, tasks, evidence, and search;
- document-specific for page identity, scale, and markup geometry;
- based on one current specification set per scope plus immutable accepted-result snapshots;
- navigated from the left, worked from the canvas and bottom workspace, and reviewed through Chat, tasks, and artifacts on the right.

It does not justify scope versions, nested scope items, a document-version-control interface, or a second product shell.

Two architecture corrections are required before implementation:

1. a cloud-synced or reparse-point project root must not host a live SQLite WAL database;
2. the scope specification contract needs a typed `Custom Assembly` fallback with manual calculation status for real hybrid systems that do not match the four current calculators.

Several document-catalog improvements are also required, but they are projections and metadata over the same files rather than new product layers.

## 2. Read-Only Boundary

The selected folder was inspected without creating `.redbeam`, changing source documents, opening files for write access, or modifying application code.

The pass covered:

- folder and file inventory;
- representative PDF metadata, page labels, bookmarks, annotations, and extracted text;
- exact-file and base-page fingerprint comparisons;
- representative specification and meeting-note content;
- the presence and intended role suggested by workbook filenames.

The pass did not:

- execute the future REDBEAM interface against this folder;
- perform or certify a takeoff;
- establish drawing scale by calibration;
- inspect DWG, SKP, 3DM, or Grasshopper model content;
- alter any project file.

## 3. Project Profile

The folder contains 88 files totaling approximately 666 MB.

| Type | Count | Observed role |
|---|---:|---|
| PDF | 43 | client drawings, technical references, meeting notes, specifications, warranty/close-out material |
| DOCX/DOTX | 23 | project, specification, release, and close-out documents and templates |
| XLSX | 4 | estimate, release tracking, packing, and commercial/change work |
| DWG | 4 | drawing exchange and coordination |
| SKP | 2 | large design/reference models |
| 3DM/3DMBAK/GH | 6 | fabrication and parametric design work |
| PNG/MSG | 6 | images and correspondence |

The folder is organized across client data, internal MAXXiT development, finance, meeting notes, schedule, shop/shipping, warranty/close-out, and a numbered Design Release structure for coordination, submittal, mockup, fabrication, and install.

This is not merely a bid set. It is an end-to-end project workspace with active design, commercial, production, installation, and close-out material.

## 4. Validation Against the Pending Workflow Questions

| Validation question | Real-project result | Product consequence |
|---|---|---|
| Real document naming and navigation | Passed with correction | The raw folder tree must remain available, but a compact view filter is needed for Current Work, Drawings and Issues, Specifications and Decisions, Deliverables, References, and All Files. |
| TOC/bookmark behavior | Passed with correction | Some PDFs have useful outline trees and some have none. Embedded bookmarks and TOC remain one surface; REDBEAM supplements missing structure with extracted sheet identity. |
| Real page labels | Passed with correction | Page labels may be numeric even when the sheet is A-413, A-414, A-415, or A-213. Displayed identity must prefer a verified embedded sheet label, then extracted sheet number, then PDF page label, then physical page number. |
| Scale handling | Architecture fit only | Scale is page-specific and must be explicit or calibrated. This read-only pass did not certify scale values or quantity geometry. |
| One cross-document scope | Passed | CL-02, CL-03, and CL-05 are discussed across draft specifications, meeting notes, client drawings, and technical references. One project-wide scope is the correct unit. |
| Earlier-result snapshot | Passed conceptually | Real specification values changed during the project. Earlier accepted quantities must retain the exact specification, scale, geometry, and source fingerprints used at the time. |
| Evidence navigation | Passed with correction | Evidence needs relative path, sheet/page identity, content region, observed fingerprint, and document issue date where available. Filename date alone is insufficient. |
| Quantity information density | Product fit passed | The bottom Workbench remains the right location for current specifications, totals, warnings, and markups grouped by document. Actual takeoff accuracy remains an implementation test. |

## 5. Document Findings

### 5.1 Drawing sets and page identity

Representative documents showed several real patterns:

- `20260505_13th Floor B&W.pdf` is one page with two useful outline entries.
- `20260519_44 Wall SD Issuance_13th Floor Only.pdf` is 14 pages with no outline and only numeric page labels.
- `20260608_44 Wall Backgrounds_Maxxit.pdf` is four pages with 18 useful outline entries, while its PDF page labels are still only 1 through 4.
- The four-page background set contains sheets A-413, A-414, A-415, and A-213 and identifies the issue as `07/02/2026 ISSUED FOR DESIGN DEVELOPMENT`.
- `20260712_44 Wall_ RCP.pdf` and `20260712_44 Wall_ RCP-MAXXIT-458.pdf` both carry the embedded page label `A-413.00` and the same July 2 issue statement despite their July 12 filename prefix.

REDBEAM therefore needs separate concepts for:

- relative file path;
- observed file date;
- filename or folder date hint;
- document or sheet issue date extracted from content;
- sheet number and title;
- user-confirmed working/preferred status.

The application must not infer “latest” solely from filename, folder name, or file-modified time.

### 5.2 Exact copies and markup variants

The May 5, May 19, and June 8 client PDFs appear as exact duplicate files in two different folder locations. Warranty and technical-reference material also contains many `Copy` variants.

Search should collapse exact duplicate content into one result with a quiet location count such as `2 copies`, while preserving every real path.

The two July 12 RCP files are a different case:

- their base page content streams match;
- their annotation sets differ;
- the MAXXIT copy contains revised measurement values and one additional line annotation.

REDBEAM should group these as **related copies of the same base drawing** and allow one to be marked **Working** or **Preferred**. This is derived document organization, not document version control: there is no required revision tree, branch, merge, or markup carry-forward workflow.

Existing PDF annotations remain source-document evidence. REDBEAM-created markups remain project-side records unless the user explicitly exports a marked copy.

### 5.3 Cloud availability

The project folder is a SharePoint/OneDrive reparse point. REDBEAM must distinguish locally available, online-only, downloading, and unavailable files.

Initial discovery should enumerate metadata without intentionally hydrating the entire project. Opening or indexing an online-only file may download that file, but bulk hydration requires a clear user action. Indexing should remain incremental and usable while large SKP, DWG, or model files are unavailable.

## 6. Scope Findings

The July 28 draft specification identifies three actual scopes:

| Scope | Product | Representative current draft values |
|---|---|---|
| CL-02 | AERO:Form Cube Open Cell Ceiling with Panels | 2 in. x 6 in. members; variable open cells; approximately 22 in. x 59 in. panels; mixed powder-coat and woodgrain finishes; perforated acoustic panels |
| CL-03 | LINE:Form Traditional Metal Baffles | 2 in. x 4 in. profile; 10 ft nominal length; 5 in. center-to-center spacing; woodgrain finish; acoustic infill; scissor clips to HD T-bar |
| CL-05 | AERO:Form Custom Cube Open Cell Modules | typical 4 ft x 4 ft modules; 1 in. x 6 in. members; variable internal spacing; two primary module types; torsion-spring/custom suspension |

CL-03 maps to the current Baffle calculator. CL-02 and CL-05 do not cleanly map to Baffle, Baffle Cassette, Panels, or Planks without misrepresenting the assembly.

The bounded correction is one additional typed form:

### Custom Assembly

One current specification set with these stable sections:

- product/system description;
- primary dimensions and module dimensions;
- member/profile dimensions and spacing pattern;
- finish and material;
- perforation and acoustic treatment;
- suspension/attachment;
- exclusions;
- notes and source references.

The form has a clear **Manual calculation** state until a validated calculator exists. It is not an arbitrary key/value editor, and it does not create nested scopes or scope versions.

Every scope specification set also needs one overall status—`Draft` or `Confirmed`—and compact source references. Status and sources belong to the current set; they are not field-level revision objects.

## 7. Real Specification Evolution

The project demonstrates why accepted-result snapshots are necessary:

- June 17 draft language described the LINE:Form baffle system as 2 in. x 4 in. at 4 in. on center.
- July 28 draft language described CL-03 as 2 in. x 4 in. at 5 in. center-to-center.
- July 28 meeting notes recorded that the baffle profile was then around 1 in. x 6 in. and might still be adjusted.
- The related custom open-cell concepts also changed in module size, profile size, and internal layout between the June and July draft language.

The UI should show only the current scope specification set, its overall status, and its evidence. When the user changes a current value, new calculations use the new value. Accepted earlier results retain the prior values and remain numerically unchanged.

This is the simplest correct approach for the real project.

## 8. Left Navigation and Search

The approved three left modes remain sufficient: Files, Document, and Search.

Inside Files, keep Working Documents, Recent Documents, and All Project Files. Add one compact **View** control rather than more navigation modes:

- Current Work;
- Drawings and Issues;
- Specifications and Decisions;
- Deliverables;
- References;
- All Files.

These are smart filters over the same catalog. All Files always exposes the real folder tree.

Document rows may quietly show:

- sheet number;
- issue date;
- Working/Preferred status;
- cloud availability;
- externally changed or missing state;
- `2 copies` or `related markup copy` where derived fingerprints support it.

Search defaults to collapsing exact duplicate hits. Advanced filters may expose document type, discipline, project phase, source/client versus internal, current versus superseded, and availability.

## 9. Spreadsheet Boundary

The project contains four native Excel workbooks:

- `2 Finance\YYMMDD-Project-Est Form.xlsx`;
- `9 Design Release\Document Release Tracker.xlsx`;
- `7 Shop Work + Shipping\Packing List.xlsx`;
- `2 Finance\Archive\Quote - COR template - excel.xlsx`.

Their locations confirm that future spreadsheet exchange spans estimates, release control, shop/shipping, and commercial changes. The approved far-future direction remains appropriate: REDBEAM may read a workbook and exchange takeoff or specification information with it, but native control of an already-open Excel workbook is not an immediate dependency.

Workbook content was not inspected because the approved spreadsheet runtime failed to load its native rendering dependency on this Windows architecture. No fallback library was used and no workbook was changed. The finding is limited to file presence and role suggested by path and filename.

## 10. Cloud-Safe Project Persistence

The folder-bound project model remains correct, but live SQLite behavior must adapt to the storage root.

### Local folder mode

For a normal local folder, `.redbeam/project.db` may be the live database using WAL, foreign keys, migrations, and checkpointing.

### Cloud-synced folder mode

For a reparse-point, OneDrive, SharePoint, or other cloud-synced root:

- `.redbeam/project.json` remains the portable project identity;
- `.redbeam/project.db` is a closed, single-file portable snapshot, not a live WAL database;
- the active transactional database lives in `%LOCALAPPDATA%\REDBEAM\Projects\<projectId>\project.db` while the project is open;
- REDBEAM checkpoints and uses SQLite's backup mechanism to create a complete temporary snapshot, closes it, and atomically replaces the portable copy;
- the local active store is retained for crash recovery;
- external snapshot changes are detected and never merged silently;
- rebuildable caches and large draft intermediates remain local in this mode unless deliberately exported.

This exception does not expand the agent's working boundary. The agent still reads only the selected project and writes project files only through approved project commands and explicit Save As. Local application storage is an implementation detail for integrity and recovery.

## 11. Implementation Acceptance Fixtures Derived from This Project

Do not copy this confidential project package into the repository. Create sanitized synthetic fixtures that reproduce its structural cases:

1. a one-page sheet with outline entries;
2. a multi-page set with useful outline entries but numeric PDF labels;
3. a multi-page set without an outline;
4. an embedded sheet label with trailing whitespace;
5. exact duplicate documents at two relative paths;
6. two PDFs with the same base page and different annotations;
7. filename date and title-block issue date disagreement;
8. online-only and locally available file states;
9. one Baffle scope and two Custom Assembly scopes;
10. an accepted result whose stored specifications remain unchanged after current specifications change.

## 12. Final Readiness Statement

The no-code product-definition run is complete.

REDBEAM's operating model fits a real architectural project without adding scope hierarchy or document version control. Implementation may proceed when authorized after incorporating:

- cloud-safe active persistence;
- the typed Custom Assembly/manual calculation form;
- derived duplicate and related-copy grouping;
- authoritative sheet/issue identity;
- cloud availability states;
- the previously identified responsive, accessibility, and Save As P0 requirements.

Quantity correctness, calibration accuracy, native Excel integration, and live end-to-end UI behavior remain implementation and test work, not conclusions of this read-only validation.
