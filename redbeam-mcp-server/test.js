#!/usr/bin/env node
const assert = require('assert');
const { bridgeToolResult, callTool, createDirectionZone, projectRequestForTool, tools } = require('./index');
const {
  CHANGE_SET_ITEM_COMMANDS,
  PROJECT_COMMAND_DEFINITIONS,
  PROJECT_COMMAND_NAMES,
  PROJECT_QUERY_DEFINITIONS,
  PROJECT_QUERY_NAMES,
} = require('./project-tools');
const { validateCapabilities, validateScopeCalculation } = require('./smoke');

function tool(name) {
  const match = tools.find(candidate => candidate.name === name);
  assert(match, `Missing MCP tool: ${name}`);
  return match;
}

async function main() {
  const capabilities = tool('redbeam_get_capabilities');
  assert.match(capabilities.description, /MCP v2/i);
  const authoritativeQuery = tool('redbeam_execute_query');
  assert(authoritativeQuery.inputSchema.required.includes('query'));
  assert.deepStrictEqual(authoritativeQuery.inputSchema.properties.query.enum, PROJECT_QUERY_NAMES);
  const proposal = tool('redbeam_propose_command');
  assert(proposal.inputSchema.required.includes('command'));
  assert(proposal.inputSchema.required.includes('payload'));
  assert.deepStrictEqual(proposal.inputSchema.properties.command.enum, PROJECT_COMMAND_NAMES);
  assert.match(proposal.description, /never means it was accepted or exported/i);
  assert.strictEqual(tool('redbeam_get_ui_state').annotations.readOnlyHint, true);
  assert.strictEqual(tool('redbeam_list_ui_actions').annotations.readOnlyHint, true);
  assert.strictEqual(tool('redbeam_screenshot_window').annotations.readOnlyHint, true);
  assert.strictEqual(tool('redbeam_invoke_ui_action').annotations.destructiveHint, false);
  assert.strictEqual(tool('redbeam_send_ui_shortcut').annotations.destructiveHint, false);
  assert.strictEqual(tool('redbeam_prepare_visual_test').annotations.idempotentHint, true);
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('activate_index'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('activate_text'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('activate_path'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('expand_all'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('hover'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('clear_hover'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('button_down'));
  assert(tool('redbeam_invoke_ui_action').inputSchema.properties.operation.enum.includes('button_up'));

  assert.strictEqual(PROJECT_QUERY_DEFINITIONS.length, 17);
  assert.strictEqual(PROJECT_COMMAND_DEFINITIONS.length, 17);
  assert.deepStrictEqual(validateCapabilities({
    protocolVersion: 2,
    queries: PROJECT_QUERY_NAMES,
    commands: PROJECT_COMMAND_NAMES,
    mutationMode: 'propose_then_review',
    projectId: 'project-1',
    documentId: 'document-1',
    windowId: 'window-1',
  }), {
    protocolVersion: 2,
    queryCount: 17,
    commandCount: 17,
    mutationMode: 'propose_then_review',
    projectId: 'project-1',
    documentId: 'document-1',
    windowId: 'window-1',
  });
  for (const definition of PROJECT_QUERY_DEFINITIONS) {
    const listed = tool(definition.toolName);
    assert.strictEqual(listed.annotations.readOnlyHint, true);
    assert(projectRequestForTool(definition.toolName, {}));
  }
  for (const definition of PROJECT_COMMAND_DEFINITIONS) {
    const listed = tool(definition.toolName);
    assert.strictEqual(listed.annotations.readOnlyHint, false);
    assert.match(listed.description, /does not mean the change was accepted/i);
  }

  assert.deepStrictEqual(
    projectRequestForTool('redbeam_get_document_navigation', {
      projectId: 'project-1',
      documentId: 'document-1',
    }),
    {
      method: 'execute_query',
      params: {
        query: 'document_navigation',
        parameters: { documentId: 'document-1' },
        projectId: 'project-1',
      },
    },
  );
  assert.deepStrictEqual(
    projectRequestForTool('redbeam_propose_create_markup', {
      projectId: 'project-1',
      documentId: 'document-1',
      pageId: 'page-1',
      kind: 'area',
      geometry: { points: [] },
      idempotencyKey: 'markup-1',
      actorId: 'contract-test',
    }),
    {
      method: 'execute_command',
      params: {
        command: 'create_markup',
        payload: { documentId: 'document-1', pageId: 'page-1', kind: 'area', geometry: { points: [] } },
        idempotencyKey: 'markup-1',
        actorId: 'contract-test',
        projectId: 'project-1',
      },
    },
  );

  const changeSet = tool('redbeam_propose_change_set');
  assert.deepStrictEqual(changeSet.inputSchema.properties.commands.items.properties.type.enum, CHANGE_SET_ITEM_COMMANDS);
  assert(!CHANGE_SET_ITEM_COMMANDS.includes('export_artifact'));
  const taskMessage = tool('redbeam_propose_submit_task_message');
  assert(taskMessage.inputSchema.properties.content.oneOf.some(schema => schema.type === 'string'));

  const direction = tool('redbeam_create_pattern_direction');
  assert.deepStrictEqual(direction.inputSchema.properties.duplicatePolicy.enum, ['replace', 'reject']);
  assert(direction.inputSchema.required.includes('scopeId'));
  assert(direction.inputSchema.required.includes('points'));
  assert(direction.inputSchema.properties.scopeDirection);
  assert.match(direction.description, /document-wide scope default/i);
  assert.match(direction.description, /mutually exclusive/i);

  const deleteScope = tool('redbeam_delete_scope');
  assert(deleteScope.inputSchema.properties.deleteManagedAnnotations);
  assert(deleteScope.inputSchema.properties.preserveManagedAnnotations);
  assert.strictEqual(tool('redbeam_create_area').inputSchema.properties.points.minItems, 3);
  assert.deepStrictEqual(tool('redbeam_create_direction_zone').inputSchema.properties.duplicatePolicy.enum, ['replace', 'reject']);

  const calculation = tool('redbeam_get_scope_calculation');
  assert(calculation.inputSchema.required.includes('scopeId'));
  assert.match(calculation.description, /status used by the .*desktop totals UI/i);
  assert.deepStrictEqual(
    validateScopeCalculation(
      {
        scopeId: 'scope-live-contract',
        available: true,
        complete: false,
        readyPages: 2,
        totalPages: 3,
        pages: [{ status: 'ready' }, { status: 'ready' }, { status: 'blocked', blocker: 'Missing scale' }],
      },
      'scope-live-contract',
    ),
    {
      scopeId: 'scope-live-contract',
      available: true,
      complete: false,
      readyPages: 2,
      totalPages: 3,
      blockedPages: 1,
    },
  );

  const rejected = bridgeToolResult({
    ok: false,
    status: 'conflict',
    code: 'direction_conflict',
    error: 'Existing orientation.',
    existingDirectionIds: ['direction-1'],
  });
  assert.strictEqual(rejected.isError, true);
  assert.strictEqual(rejected.structuredContent.code, 'direction_conflict');
  assert.match(rejected.content[0].text, /direction_conflict/);

  const v2Rejected = bridgeToolResult({ ok: false, errorCode: 'RB_SCOPE_NOT_FOUND', errorMessage: 'Missing scope.' });
  assert.strictEqual(v2Rejected.structuredContent.code, 'RB_SCOPE_NOT_FOUND');
  assert.strictEqual(v2Rejected.structuredContent.error, 'Missing scope.');

  const unconfirmedDelete = await callTool('redbeam_delete_annotation', { id: 'legacy-annotation' });
  assert.strictEqual(unconfirmedDelete.isError, true);
  assert.strictEqual(unconfirmedDelete.structuredContent.code, 'confirmation_required');

  const calls = [];
  const created = await createDirectionZone(
    {
      page: 2,
      scopeId: 'scope-1',
      points: [{ x: 0, y: 0 }, { x: 1, y: 0 }, { x: 1, y: 1 }],
      directionPoints: [{ x: 0, y: 0 }, { x: 1, y: 0 }],
    },
    async (method, params) => {
      calls.push({ method, params });
      if (method === 'create_area') {
        return { ok: true, annotation: { uniqueName: 'redbeam-area-mcp-scope-scope-1-area-uuid' } };
      }
      if (method === 'create_pattern_direction') {
        return { ok: true, annotation: { uniqueName: 'direction-uuid' } };
      }
      throw new Error(`Unexpected method: ${method}`);
    },
  );
  assert.strictEqual(created.structuredContent.ok, true);
  assert.strictEqual(calls[1].params.shapeUniqueName, 'redbeam-area-mcp-scope-scope-1-area-uuid');
  assert.strictEqual(calls[1].params.duplicatePolicy, 'replace');

  const rollbackCalls = [];
  const rolledBack = await createDirectionZone(
    {
      page: 3,
      scopeId: 'scope-2',
      directionPoints: [{ x: 0, y: 0 }, { x: 0, y: 1 }],
    },
    async (method, params) => {
      rollbackCalls.push({ method, params });
      if (method === 'create_area') {
        return { ok: true, annotation: { id: 'area-to-rollback' } };
      }
      if (method === 'create_pattern_direction') {
        return { ok: false, code: 'shape_not_found', error: 'Area missing.' };
      }
      if (method === 'delete_annotation') {
        return { ok: true, id: params.id };
      }
      throw new Error(`Unexpected method: ${method}`);
    },
  );
  assert.strictEqual(rolledBack.isError, true);
  assert.strictEqual(rolledBack.structuredContent.status, 'rolled_back');
  assert.strictEqual(rolledBack.structuredContent.areaRolledBack, true);
  assert.deepStrictEqual(rollbackCalls.map(call => call.method), ['create_area', 'create_pattern_direction', 'delete_annotation']);

  process.stdout.write('Redbeam MCP contract tests passed.\n');
}

main().catch(error => {
  process.stderr.write(`${error.stack}\n`);
  process.exit(1);
});
