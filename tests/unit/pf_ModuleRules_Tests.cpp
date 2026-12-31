//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ModuleRules_Tests.cpp -- RULES OF THE MODULES A SERVICE RECEIVES, each a named case on the module classes.
//
//   pf_ModuleRules_Tests remove_collections   removing a data collection by id removes every instance and no other
//   pf_ModuleRules_Tests retired_module       a received module is freed with the data collections received with it

#include "pf_DataCollection_Module.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"

#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_Checks = 0;
int g_Failures = 0;

void check(bool condition, const std::string& what)
{
    g_Checks++;
    if (!condition)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

pf_DataCollection_Module* collectionOf(unsigned long long id)
{
    pf_DataCollection_Module* const collection = new pf_DataCollection_Module;
    collection->setId(id);
    return collection;
}

template <class Module>
void removeFrom(const char* what)
{
    // ids 1, 2, 2, 3: the header promises that every instance of the id is removed
    Module module;
    std::vector<pf_DataCollection_Module*> collections;
    collections.push_back(collectionOf(1ULL));
    collections.push_back(collectionOf(2ULL));
    collections.push_back(collectionOf(2ULL));
    collections.push_back(collectionOf(3ULL));
    module.setDataCollections(collections);
    (void)module.removeDataCollection(2ULL, true);
    const std::vector<pf_DataCollection_Module*> left = module.getDataCollections();
    std::cout << "      " << what << ": left=" << left.size() << "\n";
    check(left.size() == 2U, std::string(what) + ": both instances of the id are removed");
    check(left.size() == 2U && left[0]->getId() == 1ULL && left[1]->getId() == 3ULL, std::string(what) + ": and the others stay, in their order");
    // the last element removed: the loop ends at the end
    (void)module.removeDataCollection(3ULL, true);
    check(module.getDataCollections().size() == 1U, std::string(what) + ": removing the last element leaves the one before it");
    for (pf_DataCollection_Module* collection_ptr : module.getDataCollections()) delete collection_ptr;
    module.clearDataCollections();
}

void caseRemoveCollections()
{
    removeFrom<pf_Rmp_Module>("a master's module");
    removeFrom<pf_Subprob_Module>("a leaf's module");
}

void caseRetiredModule()
{
    pf_Rmp_Module* const module = new pf_Rmp_Module;
    check(module->addDataCollection(collectionOf(1ULL)) == pfRet_ns::DATA_OK, "the first received collection is taken");
    check(module->addDataCollection(collectionOf(2ULL)) == pfRet_ns::DATA_OK, "the second, under its own id, is taken");
    check(module->addDataCollection(collectionOf(3ULL)) == pfRet_ns::DATA_OK, "and the third");
    const std::size_t freed = pf_DeleteReceivedRmpModule(module, nullptr);
    std::cout << "      freed=" << freed << "\n";
    check(freed == 3U, "retiring a received module frees the three data collections received with it");

    // a module replaced by one that holds a collection of its own: only what the retired one holds alone goes
    pf_Rmp_Module* const retired = new pf_Rmp_Module;
    pf_Rmp_Module replacement;
    pf_DataCollection_Module* const shared = collectionOf(7ULL);
    (void)retired->addDataCollection(shared);
    (void)retired->addDataCollection(collectionOf(8ULL));
    (void)replacement.addDataCollection(shared);
    check(pf_DeleteReceivedRmpModule(retired, &replacement) == 1U, "a collection the replacing module holds too is left to it");
    check(replacement.getDataCollections().size() == 1U && replacement.getDataCollections()[0]->getId() == 7ULL, "and is still the replacement's");
    delete shared;
    replacement.clearDataCollections();
    check(pf_DeleteReceivedRmpModule(nullptr, nullptr) == 0U, "no module: nothing to free");
}

}   // namespace

// TRIMMING AN EMPTY COLLECTION: nothing to read, nothing changed; a collection's last newline goes.
void caseTrimEmpty()
{
    pf_DataCollection_Module empty;
    empty.setData("");
    empty.trimData();
    check(empty.getData().empty(), "trim: an empty collection stays empty");
    pf_DataCollection_Module lines;
    lines.setData("1 2\n");
    lines.trimData();
    check(lines.getData() == "1 2", "trim: control: a collection's last newline is trimmed");
}

int main(int argc, char** argv)
{
    const std::string which = (argc > 1) ? argv[1] : "";
    if (which == "remove_collections") caseRemoveCollections();
    else if (which == "retired_module") caseRetiredModule();
    else if (which == "trim_empty") caseTrimEmpty();
    else
    {
        std::cout << "usage: pf_ModuleRules_Tests remove_collections|retired_module\n";
        return 2;
    }
    std::cout << g_Checks << " checks, " << g_Failures << " failed\n";
    return g_Failures == 0 ? 0 : 1;
}
