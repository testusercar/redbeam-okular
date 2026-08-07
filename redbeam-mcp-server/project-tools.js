const TARGET_PROPERTIES = {
  projectId: { type: 'string', minLength: 1, description: 'Optional project target. If supplied, it must match the project attached to this bridge.' },
  documentId: { type: 'string', minLength: 1, description: 'Optional focused-document target used to reject stale or misrouted calls.' },
  windowId: { type: 'string', minLength: 1, description: 'Optional focused-window target used to reject stale or misrouted calls.' },
};

const PROPOSAL_META_PROPERTIES = {
  ...TARGET_PROPERTIES,
  idempotencyKey: { type: 'string', minLength: 1, description: 'Replay-safe key. Reusing it with different input is rejected.' },
  actorId: { type: 'string', minLength: 1, description: 'Audit actor identifier. Defaults to mcp.' },
};

const PROJECT_TARGET_PROPERTIES = {
  projectId: TARGET_PROPERTIES.projectId,
};

const PROJECT_PROPOSAL_META_PROPERTIES = {
  ...PROJECT_TARGET_PROPERTIES,
  idempotencyKey: PROPOSAL_META_PROPERTIES.idempotencyKey,
  actorId: PROPOSAL_META_PROPERTIES.actorId,
};

const READ_ONLY_ANNOTATIONS = {
  readOnlyHint: true,
  destructiveHint: false,
  idempotentHint: true,
  openWorldHint: false,
};

const PROPOSAL_ANNOTATIONS = {
  readOnlyHint: false,
  destructiveHint: false,
  idempotentHint: false,
  openWorldHint: false,
};

const idSchema = description => ({ type: 'string', minLength: 1, description });
const objectValueSchema = description => ({ type: 'object', description });
const limitSchema = (defaultValue = 200, maximum = 1000) => ({
  type: 'integer',
  minimum: 1,
  maximum,
  default: defaultValue,
});

function objectSchema(properties = {}, required = [], options = {}) {
  return {
    type: 'object',
    properties,
    ...(required.length ? { required } : {}),
    additionalProperties: options.additionalProperties ?? false,
    ...(options.anyOf ? { anyOf: options.anyOf } : {}),
  };
}

function querySchema(properties = {}, required = []) {
  return objectSchema({ ...PROJECT_TARGET_PROPERTIES, ...properties }, required);
}

function proposalSchema(properties = {}, required = [], options = {}) {
  return objectSchema({ ...PROJECT_PROPOSAL_META_PROPERTIES, ...properties }, required, options);
}

const scopeTypeSchema = {
  type: 'string',
  enum: ['baffle', 'baffle_cassette', 'panels', 'planks', 'custom_assembly'],
};

const contentSchema = {
  oneOf: [{ type: 'string' }, { type: 'object' }, { type: 'array' }],
  description: 'Text or structured message/note content stored in the project database.',
};

const contextReferenceSchema = objectSchema({
  id: idSchema('Optional caller-supplied reference ID.'),
  documentId: idSchema('Referenced project document ID.'),
  pageId: idSchema('Referenced project page ID.'),
  markupId: idSchema('Referenced markup ID.'),
  scopeId: idSchema('Referenced scope ID.'),
  contentFingerprint: { type: 'string' },
  region: objectValueSchema('Normalized page region or other structured evidence region.'),
  label: { type: 'string' },
});

const quantitySchema = objectSchema({
  key: { type: 'string' },
  label: { type: 'string' },
  quantity: { type: 'number' },
  unit: { type: 'string' },
  details: { type: 'object' },
}, ['quantity']);

const layoutComponentSchema = objectSchema({
  documentId: idSchema('Optional project document ID.'),
  pageId: idSchema('Optional project page ID.'),
  pageNumber: { type: 'integer', minimum: 0 },
  componentKind: { type: 'string', minLength: 1 },
  geometry: objectValueSchema('Immutable normalized component geometry.'),
}, ['componentKind', 'geometry'], { additionalProperties: true });

const PROJECT_QUERY_DEFINITIONS = [
  {
    toolName: 'redbeam_get_project_summary',
    query: 'project_summary',
    description: 'Read the active project identity, storage/recovery state, active estimate, entity counts, OCR readiness, and current background job.',
    inputSchema: querySchema(),
  },
  {
    toolName: 'redbeam_list_estimates',
    query: 'estimates',
    description: 'List working estimate rounds with scope, accepted-markup, and document counts plus the active estimate ID.',
    inputSchema: querySchema(),
  },
  {
    toolName: 'redbeam_get_estimate',
    query: 'estimate',
    description: 'Read one estimate round with its independent scopes and participating documents. Defaults to the active estimate.',
    inputSchema: querySchema({ estimateId: idSchema('Estimate ID. Omit to use the active estimate.') }),
  },
  {
    toolName: 'redbeam_list_project_documents',
    query: 'documents',
    description: 'List project documents with stable IDs, relative paths, fingerprints, availability, and missing-file state.',
    inputSchema: querySchema(),
  },
  {
    toolName: 'redbeam_get_document_navigation',
    query: 'document_navigation',
    description: 'Read page IDs, zero-based page numbers, labels, dimensions, rotation, text availability, and page calibration for a project document.',
    inputSchema: querySchema({ documentId: idSchema('Project document ID whose pages should be returned.') }, ['documentId']),
  },
  {
    toolName: 'redbeam_search_project',
    query: 'search_project',
    description: 'Search the project text index and return evidence-bearing document IDs, page IDs, page numbers, relative paths, and snippets.',
    inputSchema: querySchema({
      text: { type: 'string', minLength: 1 },
      limit: limitSchema(100, 500),
    }, ['text']),
  },
  {
    toolName: 'redbeam_list_project_scopes',
    query: 'scopes',
    description: 'List project-owned scopes for an estimate, optionally including archived scopes. This is the v2 authoritative scope list.',
    inputSchema: querySchema({
      estimateId: idSchema('Estimate ID. Omit to use the active estimate.'),
      includeArchived: { type: 'boolean', default: false },
    }),
  },
  {
    toolName: 'redbeam_get_scope_workspace',
    query: 'scope_workspace',
    description: 'Read one scope, its accepted markup summary, and recent calculation runs for the shared Scope Dock/Shelf/Workbench model.',
    inputSchema: querySchema({
      scopeId: idSchema('Project scope ID.'),
      markupLimit: limitSchema(250, 1000),
    }, ['scopeId']),
  },
  {
    toolName: 'redbeam_get_page_markups',
    query: 'page_markup_projection',
    description: 'Read accepted, non-deleted project markups for one page, including normalized geometry, style, content, origin, and review state.',
    inputSchema: querySchema({ pageId: idSchema('Project page ID.') }, ['pageId']),
  },
  {
    toolName: 'redbeam_get_calculation_result',
    query: 'calculation_result',
    description: 'Read an immutable calculation snapshot with specifications, calibration, sources, geometry, warnings, formulas, totals, and quantities.',
    inputSchema: querySchema({ calculationId: idSchema('Calculation run ID.') }, ['calculationId']),
  },
  {
    toolName: 'redbeam_list_tasks',
    query: 'tasks',
    description: 'List persistent project tasks/conversations with state, timestamps, owner, and message counts.',
    inputSchema: querySchema({ limit: limitSchema() }),
  },
  {
    toolName: 'redbeam_get_task',
    query: 'task',
    description: 'Read a project task with messages, pinned evidence references, agent turns, usage, errors, and recorded tool calls.',
    inputSchema: querySchema({ taskId: idSchema('Task ID.') }, ['taskId']),
  },
  {
    toolName: 'redbeam_list_reviews',
    query: 'reviews',
    description: 'List reviewable change sets with proposed commands, canvas targets, results, actors, revision links, and decision state.',
    inputSchema: querySchema({ limit: limitSchema() }),
  },
  {
    toolName: 'redbeam_list_artifacts',
    query: 'artifacts',
    description: 'List project-managed draft/review artifacts and their Save As lifecycle state. This does not export files.',
    inputSchema: querySchema({ limit: limitSchema() }),
  },
  {
    toolName: 'redbeam_list_legacy_imports',
    query: 'legacy_imports',
    description: 'List legacy REDBEAM import and conflict reports, optionally only unresolved conflicts.',
    inputSchema: querySchema({
      unresolvedOnly: { type: 'boolean', default: false },
      limit: limitSchema(),
    }),
  },
  {
    toolName: 'redbeam_list_activity',
    query: 'activity',
    description: 'Read the project activity/audit stream with stable entity IDs, command origin, actor, details, and timestamps.',
    inputSchema: querySchema({ limit: limitSchema() }),
  },
  {
    toolName: 'redbeam_get_job_status',
    query: 'job_status',
    description: 'Read a background job state, progress, cancellation flag, input, result, error, and timestamps.',
    inputSchema: querySchema({ jobId: idSchema('Background job ID.') }, ['jobId']),
  },
];

const PROJECT_COMMAND_DEFINITIONS = [
  {
    toolName: 'redbeam_propose_create_estimate',
    command: 'create_estimate',
    description: 'Propose a new independent estimate round for in-app review.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied estimate ID.'),
      name: { type: 'string', minLength: 1 },
      notes: contentSchema,
    }, ['name']),
  },
  {
    toolName: 'redbeam_propose_copy_estimate',
    command: 'copy_estimate',
    description: 'Propose copying an estimate and its scope definitions into a new independent bidding round.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied estimate ID.'),
      sourceEstimateId: idSchema('Estimate to copy.'),
      name: { type: 'string', minLength: 1 },
    }, ['sourceEstimateId', 'name']),
  },
  {
    toolName: 'redbeam_propose_create_scope',
    command: 'create_scope',
    description: 'Propose a project-owned scope in an estimate. Acceptance is required before it becomes active project state.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied scope ID.'),
      estimateId: idSchema('Estimate that will own the scope. Omit to use the active estimate.'),
      label: { type: 'string', minLength: 1 },
      scopeType: scopeTypeSchema,
      color: { type: 'string', pattern: '^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$' },
      specifications: objectValueSchema('Typed scope specification snapshot.'),
    }, ['label', 'scopeType']),
  },
  {
    toolName: 'redbeam_propose_update_scope_specifications',
    command: 'update_scope_specifications',
    description: 'Propose replacing a scope specification snapshot and optionally its label, color, or type.',
    inputSchema: proposalSchema({
      scopeId: idSchema('Project scope ID.'),
      specifications: objectValueSchema('Complete replacement specification snapshot.'),
      label: { type: 'string', minLength: 1 },
      color: { type: 'string', pattern: '^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$' },
      scopeType: scopeTypeSchema,
    }, ['scopeId', 'specifications']),
  },
  {
    toolName: 'redbeam_propose_archive_scope',
    command: 'archive_scope',
    description: 'Propose archiving or restoring a project scope without deleting its historical records.',
    inputSchema: proposalSchema({
      scopeId: idSchema('Project scope ID.'),
      archived: { type: 'boolean', default: true },
    }, ['scopeId']),
  },
  {
    toolName: 'redbeam_propose_set_page_calibration',
    command: 'set_page_calibration',
    description: 'Propose a canonical feet-per-PDF-point calibration for one project page.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied calibration ID.'),
      documentId: idSchema('Project document ID.'),
      pageId: idSchema('Project page ID.'),
      feetPerPdfPoint: { type: 'number', exclusiveMinimum: 0 },
      source: { type: 'string' },
    }, ['documentId', 'pageId', 'feetPerPdfPoint']),
  },
  {
    toolName: 'redbeam_propose_create_markup',
    command: 'create_markup',
    description: 'Propose a normalized project markup using the same project command and review path as native Chat.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied markup ID.'),
      documentId: idSchema('Project document ID.'),
      pageId: idSchema('Project page ID.'),
      scopeId: idSchema('Optional scope assignment.'),
      kind: { type: 'string', minLength: 1 },
      geometry: objectValueSchema('Normalized page geometry.'),
      style: { type: 'object' },
      content: { type: 'object' },
    }, ['documentId', 'pageId', 'kind', 'geometry']),
  },
  {
    toolName: 'redbeam_propose_update_markup',
    command: 'update_markup',
    description: 'Propose an accepted markup geometry/style/content update. Deleted markups cannot be edited.',
    inputSchema: proposalSchema({
      markupId: idSchema('Project markup ID.'),
      geometry: objectValueSchema('Replacement normalized geometry.'),
      style: { type: 'object' },
      content: { type: 'object' },
    }, ['markupId'], { anyOf: [{ required: ['geometry'] }, { required: ['style'] }, { required: ['content'] }] }),
  },
  {
    toolName: 'redbeam_propose_assign_markup',
    command: 'assign_markup',
    description: 'Propose assigning a markup to a project scope. Supply an empty scopeId to make it intentionally unscoped.',
    inputSchema: proposalSchema({
      markupId: idSchema('Project markup ID.'),
      scopeId: { type: 'string', description: 'Target scope ID, or an empty string to unassign.' },
    }, ['markupId', 'scopeId']),
  },
  {
    toolName: 'redbeam_propose_delete_markup',
    command: 'delete_markup',
    description: 'Propose soft-deleting a project markup. User acceptance is required and the markup remains restorable.',
    inputSchema: proposalSchema({ markupId: idSchema('Project markup ID.') }, ['markupId']),
  },
  {
    toolName: 'redbeam_propose_restore_markup',
    command: 'restore_markup',
    description: 'Propose restoring a soft-deleted project markup.',
    inputSchema: proposalSchema({ markupId: idSchema('Project markup ID.') }, ['markupId']),
  },
  {
    toolName: 'redbeam_propose_run_scope_calculation',
    command: 'run_scope_calculation',
    description: 'Propose recording a deterministic scope calculation with immutable input snapshots, warnings, formulas, quantities, and layout components.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied calculation ID.'),
      scopeId: idSchema('Project scope ID.'),
      accepted: { type: 'boolean', default: false },
      engineVersion: { type: 'string' },
      specificationsSnapshot: { type: 'object' },
      calibrationSnapshot: { type: 'object' },
      sourceSnapshot: { type: 'object' },
      geometrySnapshot: { type: 'object' },
      warnings: { type: 'array' },
      formulas: { type: 'object' },
      resultSummary: { type: 'object' },
      quantities: { type: 'array', items: quantitySchema },
      layoutComponents: { type: 'array', items: layoutComponentSchema },
    }, ['scopeId']),
  },
  {
    toolName: 'redbeam_propose_freeze_layout',
    command: 'freeze_layout',
    description: 'Propose freezing all stored layout components for a calculation run.',
    inputSchema: proposalSchema({ calculationId: idSchema('Calculation run ID.') }, ['calculationId']),
  },
  {
    toolName: 'redbeam_propose_create_task',
    command: 'create_task',
    description: 'Propose creating a persistent project-wide task/conversation.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied task ID.'),
      title: { type: 'string', minLength: 1 },
    }, ['title']),
  },
  {
    toolName: 'redbeam_propose_submit_task_message',
    command: 'submit_task_message',
    description: 'Propose adding a structured message and temporarily pinned evidence references to a project task.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied message ID.'),
      taskId: idSchema('Task ID.'),
      role: { type: 'string', enum: ['user', 'assistant', 'system'], default: 'user' },
      content: contentSchema,
      provider: { type: 'string' },
      contextReferences: { type: 'array', items: contextReferenceSchema },
    }, ['taskId', 'content']),
  },
  {
    toolName: 'redbeam_propose_change_set',
    command: 'propose_change_set',
    description: 'Propose one atomic, reviewable change set containing multiple supported project commands. Acceptance/rejection/revision remain manual REDBEAM actions.',
    inputSchema: proposalSchema({
      taskId: idSchema('Optional task associated with the proposal.'),
      title: { type: 'string', minLength: 1 },
      summary: { type: 'object' },
      commands: {
        type: 'array',
        minItems: 1,
        items: objectSchema({
          type: { type: 'string' },
          payload: { type: 'object' },
        }, ['type', 'payload']),
      },
    }, ['commands']),
  },
  {
    toolName: 'redbeam_propose_generate_artifact',
    command: 'generate_artifact',
    description: 'Propose creating project-managed artifact metadata in a draft/review state. This never writes or exports the final user file.',
    inputSchema: proposalSchema({
      id: idSchema('Optional caller-supplied artifact ID.'),
      taskId: idSchema('Optional task associated with the artifact.'),
      artifactType: { type: 'string', minLength: 1 },
      title: { type: 'string', minLength: 1 },
      initialState: { type: 'string', enum: ['draft', 'under_review', 'accepted_pending_save'], default: 'draft' },
      managedPath: { type: 'string', description: 'Project-managed draft path only; not a final export destination.' },
      metadata: { type: 'object' },
    }, ['artifactType', 'title']),
  },
];

const PROJECT_QUERY_NAMES = PROJECT_QUERY_DEFINITIONS.map(definition => definition.query);
const PROJECT_COMMAND_NAMES = PROJECT_COMMAND_DEFINITIONS.map(definition => definition.command);
const CHANGE_SET_ITEM_COMMANDS = PROJECT_COMMAND_NAMES.filter(name => name !== 'propose_change_set');

const changeSetDefinition = PROJECT_COMMAND_DEFINITIONS.find(definition => definition.command === 'propose_change_set');
changeSetDefinition.inputSchema.properties.commands.items.properties.type.enum = CHANGE_SET_ITEM_COMMANDS;

const projectQueryTools = PROJECT_QUERY_DEFINITIONS.map(definition => ({
  name: definition.toolName,
  description: definition.description,
  inputSchema: definition.inputSchema,
  annotations: READ_ONLY_ANNOTATIONS,
}));

const projectCommandTools = PROJECT_COMMAND_DEFINITIONS.map(definition => ({
  name: definition.toolName,
  description: `${definition.description} A successful call creates a proposal; it does not mean the change was accepted.`,
  inputSchema: definition.inputSchema,
  annotations: PROPOSAL_ANNOTATIONS,
}));

const queryByTool = new Map(PROJECT_QUERY_DEFINITIONS.map(definition => [definition.toolName, definition.query]));
const commandByTool = new Map(PROJECT_COMMAND_DEFINITIONS.map(definition => [definition.toolName, definition.command]));

function take(object, key) {
  if (!Object.prototype.hasOwnProperty.call(object, key)) return undefined;
  const value = object[key];
  delete object[key];
  return value;
}

function projectRequestForTool(name, args = {}) {
  const query = queryByTool.get(name);
  const command = commandByTool.get(name);
  if (!query && !command) return null;

  const remaining = { ...(args || {}) };
  const projectId = take(remaining, 'projectId');
  const target = {
    ...(projectId ? { projectId } : {}),
  };

  if (query) {
    return { method: 'execute_query', params: { query, parameters: remaining, ...target } };
  }

  const idempotencyKey = take(remaining, 'idempotencyKey');
  const actorId = take(remaining, 'actorId');
  return {
    method: 'execute_command',
    params: {
      command,
      payload: remaining,
      ...(idempotencyKey ? { idempotencyKey } : {}),
      ...(actorId ? { actorId } : {}),
      ...target,
    },
  };
}

module.exports = {
  CHANGE_SET_ITEM_COMMANDS,
  PROJECT_COMMAND_DEFINITIONS,
  PROJECT_COMMAND_NAMES,
  PROJECT_QUERY_DEFINITIONS,
  PROJECT_QUERY_NAMES,
  PROPOSAL_META_PROPERTIES,
  READ_ONLY_ANNOTATIONS,
  TARGET_PROPERTIES,
  projectCommandTools,
  projectQueryTools,
  projectRequestForTool,
};
