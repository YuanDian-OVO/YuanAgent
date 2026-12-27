// Offline regression coverage for the local file-history transaction.
#ifdef AGENT_POLICY_TESTS
static void runFileHistoryChecks(const std::wstring& testParent,
                                 const AgentPolicy& full) {
    std::printf("[file undo]\n");
    const std::wstring base = testJoin(testParent, L"file-undo-tests");
    const std::wstring workspace = testJoin(base, L"work space");
    const std::wstring store = testJoin(base, L"history store");
    CreateDirectoryW(base.c_str(), NULL);
    CreateDirectoryW(workspace.c_str(), NULL);
    AgentPolicy fullInHistoryWorkspace = full;
    fullInHistoryWorkspace.workspace = workspace;
    const std::wstring alpha = testJoin(workspace, L"alpha.txt");
    const std::wstring added = testJoin(workspace, L"added.txt");
    const std::wstring copySource = testJoin(workspace, L"copy-source.txt");
    const std::wstring copied = testJoin(workspace, L"copied.txt");
    const std::wstring replace = testJoin(workspace, L"replace.txt");
    const std::wstring moveSource = testJoin(workspace, L"move-source.txt");
    const std::wstring moved = testJoin(workspace, L"moved.txt");
    const std::wstring removedFile = testJoin(workspace, L"delete-me.txt");
    const std::wstring removedTree = testJoin(workspace, L"tree");
    const std::wstring treeFile = testJoin(removedTree, L"nested\\leaf.txt");
    const std::wstring nestedDir = testJoin(workspace, L"deep\\a\\b");
    CreateDirectoryW(testJoin(workspace, L"tree").c_str(), NULL);
    CreateDirectoryW(testJoin(removedTree, L"nested").c_str(), NULL);
    const bool seeded = testWriteRaw(alpha, "alpha original") &&
        testWriteRaw(copySource, "copy payload") && testWriteRaw(replace, "replace original") &&
        testWriteRaw(moveSource, "move payload") && testWriteRaw(removedFile, "delete payload") &&
        testWriteRaw(treeFile, "nested payload");
    policyCheck(seeded, "file undo: seed files and directories");

    AgentFileUndoTransaction tx;
    agentFileUndoBegin(tx, store, L"file undo integration", workspace);
    std::string result = executeTool(testCall("write_file",
        "{\"path\":\"alpha.txt\",\"content\":\"alpha overwritten\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Wrote ") && testReadRaw(alpha, result), "file undo: overwrite succeeds before commit");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"alpha.txt\",\"old_text\":\"overwritten\",\"new_text\":\"edited\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Edited "), "file undo: edit succeeds before commit");
    result = executeTool(testCall("write_file",
        "{\"path\":\"added.txt\",\"content\":\"new material\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Wrote "), "file undo: create succeeds before commit");
    result = executeTool(testCall("copy_file",
        "{\"source\":\"copy-source.txt\",\"destination\":\"copied.txt\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Copied "), "file undo: copy succeeds before commit");
    result = executeTool(testCall("copy_file",
        "{\"source\":\"copy-source.txt\",\"destination\":\"replace.txt\",\"overwrite\":\"true\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Copied "), "file undo: overwriting copy succeeds before commit");
    result = executeTool(testCall("move_file",
        "{\"source\":\"move-source.txt\",\"destination\":\"moved.txt\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Moved "), "file undo: move succeeds before commit");
    result = executeTool(testCall("delete_path", "{\"path\":\"delete-me.txt\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Deleted file"), "file undo: file delete succeeds before commit");
    result = executeTool(testCall("delete_path", "{\"path\":\"tree\",\"recursive\":\"true\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Deleted directory"), "file undo: recursive delete succeeds before commit");
    result = executeTool(testCall("create_directory", "{\"path\":\"deep\\\\a\\\\b\"}"), fullInHistoryWorkspace, &tx);
    policyCheck(beginsWith(result, "Created directory"), "file undo: nested directory creation succeeds before commit");

    std::wstring notice;
    bool warning = true;
    const bool committed = agentFileUndoCommit(tx, notice, warning);
    policyCheck(committed && !warning && !notice.empty() && tx.actions == 9,
                "file undo: transaction commits nine real modifications");
    const DWORD storeAttributes = GetFileAttributesW(store.c_str());
    const bool historyDirectoryReady = storeAttributes != INVALID_FILE_ATTRIBUTES &&
                                       (storeAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    policyCheck(historyDirectoryReady, "file undo: local history directory is created");
    AgentFileUndoTxnInfo info;
    std::string error;
    policyCheck(agentFileUndoLatest(store, info, error) && info.actions == 9 &&
                info.title == L"file undo integration" && agentFileUndoIdSafe(info.id),
                "file undo: latest committed task is discovered across restart-style lookup");
    const std::string id = info.id;
    const bool restored = agentFileUndoApply(store, id, notice, error);
    // The restore above must put every pre-transaction path and byte back.
    std::string actual;
    policyCheck(testReadRaw(alpha, actual) && actual == "alpha original",
                "file undo: overwritten and edited file returns to original bytes");
    policyCheck(!testFileExists(added) && !testFileExists(copied) && !testFileExists(moved),
                "file undo: created copies and moved destinations are removed");
    policyCheck(testReadRaw(replace, actual) && actual == "replace original",
                "file undo: overwritten destination returns to original bytes");
    policyCheck(testReadRaw(moveSource, actual) && actual == "move payload" && !testFileExists(moved),
                "file undo: moved source is restored");
    policyCheck(testReadRaw(removedFile, actual) && actual == "delete payload",
                "file undo: deleted file content is restored");
    policyCheck(testReadRaw(treeFile, actual) && actual == "nested payload" &&
                testReadRaw(copySource, actual) && actual == "copy payload",
                "file undo: deleted directory tree and untouched neighbors are restored");
    policyCheck(!testFileExists(testJoin(workspace, L"deep")),
                "file undo: newly created highest missing directory is removed");
    policyCheck(restored && error.empty() && notice == L"已撤销文件改动：file undo integration",
                "file undo: restore reports success without exposing internal paths");
    policyCheck(!agentFileUndoLatest(store, info, error),
                "file undo: restored task is no longer offered");

    // A successful-looking edit that changes nothing must not create a new task.
    AgentFileUndoTransaction noop;
    agentFileUndoBegin(noop, store, L"no-op", workspace);
    result = executeTool(testCall("edit_file",
        "{\"path\":\"alpha.txt\",\"old_text\":\"not present\",\"new_text\":\"ignored\"}"), fullInHistoryWorkspace, &noop);
    notice.clear(); warning = false;
    policyCheck(beginsWith(result, "Error:") && agentFileUndoCommit(noop, notice, warning) &&
                noop.actions == 0 && !agentFileUndoLatest(store, info, error),
                "file undo: failed no-op edit does not create an undo task");

    // A later edit is a conflict and must leave the newer bytes untouched.
    AgentFileUndoTransaction first;
    agentFileUndoBegin(first, store, L"conflict test", workspace);
    result = executeTool(testCall("write_file",
        "{\"path\":\"alpha.txt\",\"content\":\"first agent change\"}"), fullInHistoryWorkspace, &first);
    policyCheck(agentFileUndoCommit(first, notice, warning) && agentFileUndoLatest(store, info, error),
                "file undo: conflict fixture is committed");
    policyCheck(testWriteRaw(alpha, "newer manual change"), "file undo: conflict fixture has a later manual edit");
    const std::string conflictId = info.id;
    error.clear();
    policyCheck(!agentFileUndoApply(store, conflictId, notice, error) &&
                error.compare(0, 9, "CONFLICT:") == 0,
                "file undo: a later external edit is detected before restoring anything");
    policyCheck(testReadRaw(alpha, actual) && actual == "newer manual change",
                "file undo: conflict leaves the newer file contents intact");
    policyCheck(agentFileUndoLatest(store, info, error) && info.id == conflictId,
                "file undo: conflicted task remains available rather than claiming success");

    // A failed backup directory must prevent the file tool from touching disk.
    const std::wstring blocker = testJoin(base, L"history-is-a-file");
    testWriteRaw(blocker, "not a directory");
    const std::wstring blockedTarget = testJoin(workspace, L"blocked-write.txt");
    AgentFileUndoTransaction blocked;
    agentFileUndoBegin(blocked, blocker, L"blocked", workspace);
    result = executeTool(testCall("write_file",
        "{\"path\":\"blocked-write.txt\",\"content\":\"must not land\"}"), fullInHistoryWorkspace, &blocked);
    policyCheck(beginsWith(result, "Error: file was not changed because the undo backup could not be created") &&
                !testFileExists(blockedTarget),
                "file undo: backup setup failure prevents the write");
    policyCheck(agentFileUndoCommit(blocked, notice, warning) && !warning && notice.empty(),
                "file undo: blocked backup creates no undo task");

    // The checkpoint reader must not accept traversal-shaped task identifiers.
    error.clear();
    policyCheck(!agentFileUndoApply(store, "txn-..\\blocked-write", notice, error) &&
                !error.empty(), "file undo: unsafe transaction identifiers are rejected");

    std::string cleanupError;
    unsigned long long cleanupCount = 0;
    capRemoveTree(base, 0, cleanupError, cleanupCount);
}
#endif
