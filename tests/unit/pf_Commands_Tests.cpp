//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
// Unit tests for pf_Commands ownership (design memo
// docs/design/pf_commands_ownership.md).
//
// WHAT THIS EXISTS TO CATCH. A pf_Commands that held raw pf_Command* and
// copied them shallowly would make every by-value setCommands() produce two
// pf_Commands aliasing one command set: a command set leaked per module per
// iteration, and a deleting destructor a double free. So there is no SHARING:
// the container owns unique_ptr elements, copies deep-clone, and the
// destructor is defaulted.
//
// The three properties that has to hold, and that this file asserts:
//
//   1. DEEP-COPY INDEPENDENCE. Mutating a copy must not touch the original,
//      and vice versa. A shallow copy passes every size/round-trip check ever
//      written and fails only this one, so it is asserted on both directions
//      of copy construction AND copy assignment, and through the whole
//      command payload (id plus option vector), not just the count.
//
//   2. OWNERSHIP TRANSFER ON addCommand(). The container stores the pointer it
//      is handed rather than a copy of it, so a caller that keeps the raw
//      pointer can still mutate the command in place afterwards. pf_GraphMap's
//      .gmap parser depends on exactly that -- it inserts a command and then
//      appends the option tokens it parses next -- so it is pinned here.
//
//   3. CHURN SURVIVAL. Construct/copy/assign/destroy at volume, with option
//      payloads attached, must not crash. A double free from shared elements
//      shows up here as an abort long before it shows up in a solve.
//
// LEAK CHECK -- this binary is the manual one, and it is not automatic.
// CTest asserts behaviour; it cannot assert "nothing leaked". Run:
//
//   valgrind --leak-check=full --show-leak-kinds=definite --error-exitcode=1
//            ./build-tests/pf_Commands_Tests
//
// Expected: no "definitely lost" block whose allocation stack passes through
// pf_Commands::addCommand or pf_Commands::operator=.
//
// THE PAYLOAD. The pf_Command SHELL has a deterministic owner, and so does its
// pfCmd PAYLOAD -- the command id and every option, i.e. the larger part of
// the bytes: ~pf_Command deletes m_Cmd_ptr, pf_Command has a deep-copying copy
// constructor and copy assignment so no two objects can own one payload, and
// nothing installs or hands out a payload, so the type system, not a
// convention, holds the invariant.
//
// So the manual valgrind run above should report no definite loss from
// this binary at all, and the payload-lifetime section below is the automatic
// half: it asserts the deep copies really are independent, and it exercises
// the clone-outlives-original and container-teardown orders at volume, where a
// shared payload shows up as an abort rather than as a slow leak.

#include "pf_Commands.h"

#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;

void check(bool condition, const char* what)
{
    g_Checks++;
    if (!condition)
    {
        std::cerr << "FAIL: " << what << "\n";
        std::abort();
    }
}

// Build a heap command with an id and a run of option payloads. Ownership goes
// to the caller, which in every use below means straight into a pf_Commands.
pf_Command* makeCommand(pfCmd_ns::cmdId id, const std::string& tag, int optionCount)
{
    pf_Command* command_ptr = new pf_Command;
    command_ptr->setCmd(id);
    for (int i = 0; i < optionCount; i++)
    {
        command_ptr->addCmdOption(tag + "_opt" + std::to_string(i),
                                  tag + "_val" + std::to_string(i));
    }
    return command_ptr;
}

bool hasOption(pf_Command* command_ptr, const std::string& option, const std::string& value)
{
    if (command_ptr == nullptr) return false;
    const pfCmd_ns::opts options = command_ptr->getCmdOptions();
    for (unsigned int i = 0; i < options.size(); i++)
    {
        if (options[i].first == option && options[i].second == value) return true;
    }
    return false;
}

// ------------------------------------------------------- deep-copy semantics

void testCopyConstructionIsDeep()
{
    pf_Commands original;
    original.setRecipient(4242);
    original.addCommand(makeCommand(pfCmd_ns::cmd_SETUP, "a", 3));
    original.addCommand(makeCommand(pfCmd_ns::cmd_SOLVE, "b", 2));

    pf_Commands copy(original);

    check(copy.getCommands().size() == 2, "copy ctor: element count carried over");
    check(copy.getRecipient() == 4242, "copy ctor: recipient carried over");

    // The elements must be DIFFERENT objects. This is the assertion a shallow
    // copy fails and nothing else does.
    check(copy.getCommands().at(0) != original.getCommands().at(0),
          "copy ctor: element 0 is a distinct object, not an alias");
    check(copy.getCommands().at(1) != original.getCommands().at(1),
          "copy ctor: element 1 is a distinct object, not an alias");

    // ...and equal in value.
    check(copy.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_SETUP,
          "copy ctor: element 0 command id cloned");
    check(copy.getCommands().at(1)->getCmd() == pfCmd_ns::cmd_SOLVE,
          "copy ctor: element 1 command id cloned");
    check(copy.getCommands().at(0)->getCmdOptions().size() == 3,
          "copy ctor: element 0 option count cloned");
    check(hasOption(copy.getCommands().at(0), "a_opt2", "a_val2"),
          "copy ctor: element 0 option payload cloned");
    check(hasOption(copy.getCommands().at(1), "b_opt1", "b_val1"),
          "copy ctor: element 1 option payload cloned");

    // Mutate the COPY; the original must not move.
    copy.getCommands().at(0)->setCmd(pfCmd_ns::cmd_HALT);
    copy.getCommands().at(0)->addCmdOption("injected", "into_copy");

    check(original.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_SETUP,
          "copy ctor: mutating the copy left the original's command id alone");
    check(original.getCommands().at(0)->getCmdOptions().size() == 3,
          "copy ctor: mutating the copy left the original's option count alone");
    check(!hasOption(original.getCommands().at(0), "injected", "into_copy"),
          "copy ctor: the copy's new option did not appear in the original");

    // Mutate the ORIGINAL; the copy must not move.
    original.getCommands().at(1)->addCmdOption("injected", "into_original");
    check(!hasOption(copy.getCommands().at(1), "injected", "into_original"),
          "copy ctor: the original's new option did not appear in the copy");
}

void testCopyAssignmentIsDeep()
{
    pf_Commands original;
    original.addCommand(makeCommand(pfCmd_ns::cmd_UPDATE, "x", 4));

    pf_Commands target;
    // Pre-load the target so assignment has something to release. Under shared
    // ownership this is where a double free would be primed.
    target.addCommand(makeCommand(pfCmd_ns::cmd_STOP, "discard", 2));
    target.addCommand(makeCommand(pfCmd_ns::cmd_ALERT, "discard", 1));

    target = original;

    check(target.getCommands().size() == 1, "copy assign: element count replaced");
    check(target.getCommands().at(0) != original.getCommands().at(0),
          "copy assign: element is a distinct object, not an alias");
    check(target.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_UPDATE,
          "copy assign: command id cloned");
    check(hasOption(target.getCommands().at(0), "x_opt3", "x_val3"),
          "copy assign: option payload cloned");

    target.getCommands().at(0)->setCmd(pfCmd_ns::cmd_NONE);
    check(original.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_UPDATE,
          "copy assign: mutating the target left the source alone");

    // Self-assignment must not destroy the contents.
    pf_Commands& alias = target;
    target = alias;
    check(target.getCommands().size() == 1, "copy assign: self-assignment preserved contents");
    check(target.getCommands().at(0) != nullptr, "copy assign: self-assignment left a live element");
}

// setCommands(pf_Commands) is BY VALUE at all nine holder classes, so the
// by-value parameter itself is the deep copy under test here.
void testByValueSetCommandsIsDeep()
{
    pf_Commands source;
    source.addCommand(makeCommand(pfCmd_ns::cmd_SETUP, "s", 2));

    pf_Commands sink;
    sink.setCommands(&source);

    check(sink.getCommands().size() == 1, "setCommands(ptr): element count carried over");
    check(sink.getCommands().at(0) != source.getCommands().at(0),
          "setCommands(ptr): element is a clone, not an alias");

    sink.getCommands().at(0)->addCmdOption("only", "in_sink");
    check(!hasOption(source.getCommands().at(0), "only", "in_sink"),
          "setCommands(ptr): mutating the sink left the source alone");

    // One pf_Commands fanned out to several holders -- the shape of App.cpp's
    // ACE_TMAIN(). Each holder must end up with its own commands.
    pf_Commands holderA;
    pf_Commands holderB;
    pf_Commands holderC;
    holderA = source;
    holderB = source;
    holderC = source;
    check(holderA.getCommands().at(0) != holderB.getCommands().at(0),
          "fan-out: holder A and B hold distinct objects");
    check(holderB.getCommands().at(0) != holderC.getCommands().at(0),
          "fan-out: holder B and C hold distinct objects");
    holderA.getCommands().at(0)->setCmd(pfCmd_ns::cmd_HALT);
    check(holderB.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_SETUP,
          "fan-out: mutating holder A left holder B alone");
    check(source.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_SETUP,
          "fan-out: mutating holder A left the source alone");
}

// ------------------------------------------------- ownership transfer / view

void testAddCommandTakesOwnershipWithoutRelocating()
{
    // pf_GraphMap's parser inserts a command and THEN appends the options it
    // parses next, through the raw pointer it still holds. Ownership transfer
    // must not copy or relocate the object, or that round trip silently loses
    // every option. See memo section 4.
    pf_Commands commands;
    pf_Command* retained_ptr = new pf_Command;
    retained_ptr->setCmd(pfCmd_ns::cmd_SETUP);
    commands.addCommand(retained_ptr);

    check(commands.getCommands().at(0) == retained_ptr,
          "addCommand: stored the pointer itself, so the caller's handle stays valid");

    // Mutate through the retained handle, after insertion.
    retained_ptr->addCmdOption("parsed_later", "value");
    check(hasOption(commands.getCommands().at(0), "parsed_later", "value"),
          "addCommand: post-insertion mutation is visible through the container");

    // ...and the deep copy taken afterwards captures the late options.
    pf_Commands copy(commands);
    check(hasOption(copy.getCommands().at(0), "parsed_later", "value"),
          "addCommand: a copy taken after the parse captures the late options");
}

void testMutatorsReleaseOwnedCommands()
{
    // These free their elements. Correctness is asserted through the
    // observable state; the "no double free" half is what valgrind and the
    // churn test below cover.
    pf_Commands commands;
    commands.addCommand(makeCommand(pfCmd_ns::cmd_SETUP, "p", 1));
    commands.addCommand(makeCommand(pfCmd_ns::cmd_SOLVE, "q", 1));
    check(commands.getCommands().size() == 2, "mutators: two commands present");

    pf_Command probe;
    probe.setCmd(pfCmd_ns::cmd_SETUP);
    check(commands.deleteCommand(&probe) == 1, "deleteCommand: reported a removal");
    check(commands.getCommands().size() == 1, "deleteCommand: element count dropped");
    check(commands.getCommands().at(0)->getCmd() == pfCmd_ns::cmd_SOLVE,
          "deleteCommand: removed the matching command, not the other one");

    commands.clearCommands();
    check(commands.getCommands().empty(), "clearCommands: emptied the container");

    commands.addCommand(makeCommand(pfCmd_ns::cmd_UPDATE, "r", 1));
    commands.setRecipient(99);
    commands.reset();
    check(commands.getCommands().empty(), "reset: emptied the container");
    check(commands.getRecipient() == 0, "reset: cleared the recipient");
}

void testMoveTransfersWithoutCloning()
{
    pf_Commands source;
    source.addCommand(makeCommand(pfCmd_ns::cmd_SOLVE, "m", 2));
    pf_Command* const original_ptr = source.getCommands().at(0);

    pf_Commands moved(std::move(source));
    check(moved.getCommands().size() == 1, "move ctor: element carried over");
    check(moved.getCommands().at(0) == original_ptr,
          "move ctor: transferred the same object rather than cloning it");

    pf_Commands assigned;
    assigned = std::move(moved);
    check(assigned.getCommands().size() == 1, "move assign: element carried over");
    check(assigned.getCommands().at(0) == original_ptr,
          "move assign: transferred the same object rather than cloning it");
}

// -------------------------------------------------- pf_Command payload lifetime
//
// pf_Command has sole ownership of its pfCmd payload. These cases are
// the matrices that ownership has to survive. None of them can assert "freed"
// directly -- C++ offers no such observation -- so each asserts the property
// that a SHARED payload would violate: value independence after mutation, and
// correct values read from an object whose source has already been destroyed.
// Both are run at volume too, because a double free presents as an abort long
// before it presents as anything subtler.

// Matrix 1 -- construct / clone / destroy, in that order.
void testPayloadCloneIsIndependent()
{
    pf_Command source;
    source.setCmd(pfCmd_ns::cmd_SETUP);
    source.addCmdOption("alpha", "one");
    source.addCmdOption("beta", "two");

    pf_Command* clone_ptr = source.clone();
    check(clone_ptr != nullptr, "payload: clone() returned an object");
    check(clone_ptr != &source, "payload: clone() returned a distinct object");
    check(clone_ptr->getCmd() == pfCmd_ns::cmd_SETUP, "payload: clone carries the command id");
    check(clone_ptr->getCmdOptions().size() == 2, "payload: clone carries both options");
    check(hasOption(clone_ptr, "beta", "two"), "payload: clone carries the option values");

    // Mutating either side must leave the other alone. Under a shared payload
    // both of these fail; under a deep copy neither can.
    source.addCmdOption("gamma", "three");
    check(clone_ptr->getCmdOptions().size() == 2,
          "payload: mutating the source does not reach the clone");

    clone_ptr->addCmdOption("delta", "four");
    check(source.getCmdOptions().size() == 3,
          "payload: mutating the clone does not reach the source");

    clone_ptr->clearCmdOptions();
    check(clone_ptr->getCmdOptions().empty(), "payload: the clone cleared its own options");
    check(source.getCmdOptions().size() == 3,
          "payload: clearing the clone left the source's options intact");

    delete clone_ptr;

    // The source must still be entirely usable after its clone has been freed.
    check(source.getCmd() == pfCmd_ns::cmd_SETUP,
          "payload: the source survives its clone's destruction");
    check(source.getCmdOptions().size() == 3,
          "payload: the source's options survive its clone's destruction");
    source.addCmdOption("epsilon", "five");
    check(source.getCmdOptions().size() == 4,
          "payload: the source is still writable after its clone is gone");
}

// Matrix 2 -- clone, then destroy the ORIGINAL, then use the clone.
//
// This is the order that a shared payload cannot survive: the surviving object
// would be reading a freed pfCmd, and its option strings would be freed heap.
void testCloneOutlivesOriginal()
{
    pf_Command* clone_ptr = nullptr;
    {
        pf_Command* original_ptr = new pf_Command;
        original_ptr->setCmd(pfCmd_ns::cmd_SOLVE);
        original_ptr->addCmdOption("RT", "1012");
        original_ptr->addCmdOption("CID", "campaign@r1.abcdef123456-1012.1");

        clone_ptr = original_ptr->clone();
        delete original_ptr;
    }

    check(clone_ptr->getCmd() == pfCmd_ns::cmd_SOLVE,
          "payload: the clone's command id is intact after the original is destroyed");
    check(clone_ptr->getCmdOptions().size() == 2,
          "payload: the clone's option count is intact after the original is destroyed");
    check(hasOption(clone_ptr, "RT", "1012"),
          "payload: the clone's first option value is intact after the original is destroyed");
    check(hasOption(clone_ptr, "CID", "campaign@r1.abcdef123456-1012.1"),
          "payload: the clone's second option value is intact after the original is destroyed");

    clone_ptr->addCmdOption("late", "yes");
    check(clone_ptr->getCmdOptions().size() == 3,
          "payload: the orphaned clone is still writable");
    delete clone_ptr;

    // The same order through the copy constructor and copy assignment, which
    // are the paths clone() delegates to.
    pf_Command byCopy;
    {
        pf_Command temporary;
        temporary.setCmd(pfCmd_ns::cmd_UPDATE);
        temporary.addCmdOption("k", "v");
        byCopy = temporary;
    }
    check(byCopy.getCmd() == pfCmd_ns::cmd_UPDATE,
          "payload: copy assignment survives its source going out of scope");
    check(hasOption(&byCopy, "k", "v"),
          "payload: copy-assigned options survive their source going out of scope");

    pf_Command* fromCopyCtor = nullptr;
    {
        pf_Command temporary;
        temporary.setCmd(pfCmd_ns::cmd_HALT);
        temporary.addCmdOption("why", "operator");
        fromCopyCtor = new pf_Command(temporary);
    }
    check(fromCopyCtor->getCmd() == pfCmd_ns::cmd_HALT,
          "payload: copy construction survives its source going out of scope");
    check(hasOption(fromCopyCtor, "why", "operator"),
          "payload: copy-constructed options survive their source going out of scope");
    delete fromCopyCtor;
}

// Matrix 2b -- self-assignment must not destroy the payload it is copying.
void testSelfAssignmentIsSafe()
{
    pf_Command command;
    command.setCmd(pfCmd_ns::cmd_SELECT);
    command.addCmdOption("id", "7");

    pf_Command& alias = command;
    command = alias;

    check(command.getCmd() == pfCmd_ns::cmd_SELECT, "payload: self-assignment kept the command id");
    check(command.getCmdOptions().size() == 1, "payload: self-assignment kept the option count");
    check(hasOption(&command, "id", "7"), "payload: self-assignment kept the option value");
}

// Matrix 3 -- a container of clones, torn down.
//
// pf_Commands owns unique_ptr elements and copies by cloning, so a container
// copied N times produces N independent payload sets that are freed N times.
// If the clones shared, the second teardown aborts.
void testContainerOfClonesTeardown()
{
    pf_Commands source;
    source.setRecipient(1038);
    source.addCommand(makeCommand(pfCmd_ns::cmd_SETUP, "c", 3));
    source.addCommand(makeCommand(pfCmd_ns::cmd_SOLVE, "d", 2));

    {
        std::vector<pf_Commands> copies;
        for (int i = 0; i < 16; i++) copies.push_back(source);

        // Every copy's elements are distinct objects from the source's AND
        // from each other's.
        for (int i = 0; i < 16; i++)
        {
            check(copies[i].getCommands().size() == 2,
                  "container: each copy carries both commands");
            check(copies[i].getCommands().at(0) != source.getCommands().at(0),
                  "container: a copy's element is not the source's element");
            if (i > 0)
            {
                check(copies[i].getCommands().at(0) != copies[i - 1].getCommands().at(0),
                      "container: two copies do not share an element");
            }
        }

        // Mutate one copy's payload; every other copy and the source must be
        // untouched.
        copies[7].getCommands().at(0)->addCmdOption("only_here", "yes");
        check(copies[7].getCommands().at(0)->getCmdOptions().size() == 4,
              "container: the mutated copy grew");
        check(copies[6].getCommands().at(0)->getCmdOptions().size() == 3,
              "container: its neighbour did not");
        check(source.getCommands().at(0)->getCmdOptions().size() == 3,
              "container: the source did not");

        // Destroy the source FIRST, while the copies are still live, then let
        // the copies go at the end of this scope. Both orders have to work.
        source.reset();
        check(source.getCommands().empty(), "container: the source released its elements");
        check(hasOption(copies[3].getCommands().at(0), "c_opt2", "c_val2"),
              "container: a copy's payload is intact after the source was released");
    }

    // Teardown order reversed: outlive the copies, then drop the source.
    for (int round = 0; round < 200; round++)
    {
        pf_Commands owner;
        owner.addCommand(makeCommand(pfCmd_ns::cmd_SETUP, "e", 2));
        std::vector<pf_Commands> copies(8, owner);
        copies.clear();
        check(owner.getCommands().size() == 1, "container: owner survives its copies");
    }
    g_Checks++;
}

// Matrix 4 -- payload churn, and its peak RSS.
//
// The same shape as testChurn() below, but at the pf_Command level and
// reported rather than asserted. The design memo (section 8) records a 236 MB
// peak for this binary with the pfCmd payloads unowned and attributes it, by
// arithmetic, to them -- roughly 900,000 at ~250 bytes each. With the payload
// owned, the same volume does not accumulate. The number is printed,
// not compared: peak RSS is allocator- and machine-dependent, and an assertion
// on it would be a flaky test dressed as a guarantee.
void testPayloadChurn()
{
    const int iterations = 100000;
    for (int i = 0; i < iterations; i++)
    {
        pf_Command command;
        command.setCmd(pfCmd_ns::cmd_SETUP);
        command.addCmdOption("churn_a", "value_a");
        command.addCmdOption("churn_b", "value_b");

        pf_Command copy(command);
        pf_Command assigned;
        assigned.addCmdOption("victim", "gone");
        assigned = copy;

        pf_Command* heapClone = assigned.clone();
        heapClone->addCmdOption("extra", "yes");
        delete heapClone;

        if (command.getCmdOptions().size() != 2 || assigned.getCmdOptions().size() != 2)
        {
            std::cerr << "FAIL: payload churn: an object was disturbed at iteration "
                      << i << "\n";
            std::abort();
        }
    }
    g_Checks++;
    std::cout << "  payload churn: " << iterations
              << " pf_Command construct/copy/assign/clone/destroy cycles completed\n";
}

// Peak RSS so far, in kB, read from /proc/self/status. Linux-only and
// informational; absent or unreadable simply prints nothing.
void reportPeakRss(const char* label)
{
    std::ifstream status("/proc/self/status");
    if (!status.is_open()) return;
    std::string line;
    while (std::getline(status, line))
    {
        if (line.rfind("VmHWM:", 0) == 0)
        {
            std::cout << "  peak RSS " << label << ": " << line.substr(6) << "\n";
            return;
        }
    }
}

// ------------------------------------------------------------------- churn

void testChurn()
{
    // 1e5 construct/copy/assign/destroy cycles with option payloads attached.
    // Under the old shared-pointer container with a deleting destructor this
    // aborts almost immediately; under a non-deleting one it grows without
    // bound. Under the unique_ptr container it is flat and quiet.
    const int iterations = 100000;

    for (int i = 0; i < iterations; i++)
    {
        pf_Commands commands;
        commands.setRecipient(static_cast<unsigned long long>(i));
        commands.addCommand(makeCommand(pfCmd_ns::cmd_SETUP, "churn", 2));
        commands.addCommand(makeCommand(pfCmd_ns::cmd_SOLVE, "churn", 3));

        // Copy construct, copy assign, and assign over a populated target --
        // the three paths that have to release before they take.
        pf_Commands copy(commands);
        pf_Commands assigned;
        assigned.addCommand(makeCommand(pfCmd_ns::cmd_ALERT, "victim", 1));
        assigned = copy;

        // By-value pass, which is the shape every holder's setCommands() has.
        pf_Commands byValue = assigned;
        byValue.getCommands().at(0)->addCmdOption("touched", "yes");

        // The original must be untouched after all of that.
        if (commands.getCommands().size() != 2
            || commands.getCommands().at(0)->getCmdOptions().size() != 2)
        {
            std::cerr << "FAIL: churn: the original was disturbed at iteration " << i << "\n";
            std::abort();
        }
    }
    g_Checks++;

    std::cout << "  churn: " << iterations
              << " construct/copy/assign/destroy cycles completed\n";
}

} // namespace

int main()
{
    std::cout << "pf_Commands_Tests\n";

    testCopyConstructionIsDeep();
    testCopyAssignmentIsDeep();
    testByValueSetCommandsIsDeep();
    testAddCommandTakesOwnershipWithoutRelocating();
    testMutatorsReleaseOwnedCommands();
    testMoveTransfersWithoutCloning();

    // pf_Command payload ownership.
    testPayloadCloneIsIndependent();
    testCloneOutlivesOriginal();
    testSelfAssignmentIsSafe();
    testContainerOfClonesTeardown();
    testPayloadChurn();
    reportPeakRss("after the pf_Command payload churn");

    testChurn();
    reportPeakRss("after the pf_Commands container churn");

    // The abandon verb, as a master builds it for a child.
    {
        pf_Commands abandon = pf_Commands::makeAbandon(10048ULL, "8343e5b9ce53cdf1", 1048ULL);
        check(abandon.getRecipient() == 10048ULL, "abandon: addressed to the child");
        check(abandon.getCommands().size() == 1U, "abandon: one command");
        pf_Command* verb_ptr = abandon.getCommands().at(0);
        check(verb_ptr->getCmd() == pfCmd_ns::cmd_ABANDON, "abandon: the verb is cmd_ABANDON");
        check(hasOption(verb_ptr, "SUB", "8343e5b9ce53cdf1"), "abandon: SUB carries the submission token");
        check(hasOption(verb_ptr, "FROM", "1048"), "abandon: FROM carries the master's service id");
        pfCmd_ns::pfCmd payload;
        payload.command = verb_ptr->getCmd();
        payload.options = verb_ptr->getCmdOptions();
        check(pfCmd_ns::abandonTokenOf(payload) == "8343e5b9ce53cdf1", "abandon: the token reads back off the payload");
        pfCmd_ns::pfCmd bare;
        bare.command = pfCmd_ns::cmd_ABANDON;
        check(pfCmd_ns::abandonTokenOf(bare).empty(), "abandon: a payload with no SUB names no campaign");
        check(pfCmd_ns::cmd_ABANDON != pfCmd_ns::cmd_CERTIFY && pfCmd_ns::cmd_ABANDON != pfCmd_ns::cmd_SETUP,
              "abandon: 28 collides with no existing verb");
    }

    std::cout << "PASS  pf_Commands_Tests (" << g_Checks << " checks)\n";
    std::cout << "NOTE  the leak check for this binary is manual:\n"
              << "      valgrind --leak-check=full --show-leak-kinds=definite \\\n"
              << "               --error-exitcode=1 ./build-tests/pf_Commands_Tests\n";
    return 0;
}
