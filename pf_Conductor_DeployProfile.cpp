//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Conductor_DeployProfile.h"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace
{

bool readString(const pf_JsonValue& object, const char* key, std::string& value)
{
    const pf_JsonValue* found = object.find(key);
    if (found == nullptr) return false;
    return found->tryGetString(value);
}

/** The keys a document may carry at the top level, and inside a host. */
bool knownTopKey(const std::string& key)
{
    return key == "schemaVersion" || key == "name" || key == "conductorHost" || key == "hosts" ||
           key == "placements" || key == "defaultHost" || key == "infoRepo" ||
           key == "onChannelLoss";
}

bool knownHostKey(const std::string& key)
{
    return key == "address" || key == "provider" || key == "ssh" || key == "layoutRoot" ||
           key == "runRoot" || key == "envScript" || key == "launcher";
}

std::string where(const std::string& path)
{
    return path.empty() ? std::string("the profile") : "the profile " + path;
}

/** An environment NAME, `[A-Za-z_][A-Za-z0-9_]*`. */
bool validEnvName(const std::string& name)
{
    if (name.empty()) return false;
    for (std::size_t i = 0U; i < name.size(); ++i)
    {
        const char c = name[i];
        const bool alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        const bool digit = c >= '0' && c <= '9';
        if (!(alpha || (i > 0U && digit))) return false;
    }
    return true;
}

} // namespace

namespace pf_DeployProfiles
{

pf_DeployProfile localProfile()
{
    pf_DeployProfile profile;
    profile.schemaVersion = kSchemaVersion;
    profile.name = "local";
    return profile;
}

std::string pathFor(const std::string& value, const std::string& home)
{
    if (value.find('/') != std::string::npos) return value;
    return (std::filesystem::path(home) / ".plasticfog" / "profiles" / (value + ".json")).string();
}

bool read(const std::string& path, pf_DeployProfile& profile, std::string& error)
{
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
    {
        error = where(path) + " cannot be read: no such file";
        return false;
    }
    pf_JsonValue document;
    if (!pf_Json::readFile(path, document))
    {
        error = where(path) + " cannot be read as JSON";
        return false;
    }
    return parse(document, path, profile, error);
}

bool parse(
    const pf_JsonValue& document,
    const std::string& path,
    pf_DeployProfile& profile,
    std::string& error)
{
    pf_DeployProfile out;
    out.file = path;

    if (!document.isObject())
    {
        error = where(path) + " is not a JSON object";
        return false;
    }
    for (const auto& entry : document.asObject())
    {
        if (!knownTopKey(entry.first))
        {
            error = where(path) + " carries an unknown key '" + entry.first + "'";
            return false;
        }
    }

    for (const char* rootKey : {"schemaVersion", "name", "conductorHost", "defaultHost", "onChannelLoss"})
    {
        const pf_JsonValue* rootValue = document.find(rootKey);
        if (rootValue != nullptr && !rootValue->isString())
        {
            error = where(path) + ": key '" + rootKey + "' is not a string";
            return false;
        }
    }
    readString(document, "schemaVersion", out.schemaVersion);
    if (out.schemaVersion != kSchemaVersion)
    {
        error = where(path) + " is not " + std::string(kSchemaVersion) + " (schemaVersion '" +
                out.schemaVersion + "')";
        return false;
    }
    if (!readString(document, "name", out.name) || out.name.empty())
    {
        error = where(path) + " has no name";
        return false;
    }
    if (out.name == "local")
    {
        error = where(path) + " may not be named 'local': that name is the built-in profile";
        return false;
    }
    if (!readString(document, "conductorHost", out.conductorHost) || out.conductorHost.empty())
    {
        error = where(path) + " has no conductorHost";
        return false;
    }

    // THE HOSTS.
    const pf_JsonValue* hosts = document.find("hosts");
    if (hosts == nullptr || !hosts->isObject() || hosts->asObject().empty())
    {
        error = where(path) + " has no hosts";
        return false;
    }
    for (const auto& entry : hosts->asObject())
    {
        pf_DeployProfileHost host;
        host.name = entry.first;
        if (!entry.second.isObject())
        {
            error = where(path) + ": host " + host.name + " is not an object";
            return false;
        }
        for (const auto& field : entry.second.asObject())
        {
            if (!knownHostKey(field.first))
            {
                error = where(path) + ": host " + host.name + " carries an unknown key '" +
                        field.first + "'";
                return false;
            }
            if (!field.second.isString())
            {
                error = where(path) + ": host " + host.name + " key '" + field.first + "' is not a string";
                return false;
            }
        }
        readString(entry.second, "address", host.address);
        readString(entry.second, "provider", host.provider);
        readString(entry.second, "ssh", host.ssh);
        readString(entry.second, "layoutRoot", host.layoutRoot);
        readString(entry.second, "runRoot", host.runRoot);
        readString(entry.second, "envScript", host.envScript);
        readString(entry.second, "launcher", host.launcher);
        if (host.address.empty())
        {
            error = where(path) + ": host " + host.name + " has no address";
            return false;
        }
        out.hosts.emplace(host.name, host);
    }
    if (out.hosts.find(out.conductorHost) == out.hosts.end())
    {
        error = where(path) + ": conductorHost '" + out.conductorHost + "' is not in hosts";
        return false;
    }

    // THE PROVIDERS, resolved and checked per host.
    for (auto& entry : out.hosts)
    {
        pf_DeployProfileHost& host = entry.second;
        const bool isConductor = host.name == out.conductorHost;
        if (host.provider.empty()) host.provider = isConductor ? "local" : (host.ssh.empty() ? "" : "ssh");
        if (host.provider != "local" && host.provider != "launch" && host.provider != "ssh")
        {
            if (!isConductor && host.ssh.empty())
            {
                error = where(path) + ": host " + host.name +
                        " has no ssh target and is not the conductor's host";
                return false;
            }
            error = where(path) + ": host " + host.name + " has provider '" + host.provider +
                    "'; the providers are local, launch and ssh";
            return false;
        }
        if (isConductor && host.provider == "ssh")
        {
            error = where(path) + ": the conductor's host " + host.name +
                    " runs under provider local or launch, not ssh";
            return false;
        }
        if (!isConductor && host.provider != "ssh")
        {
            error = where(path) + ": host " + host.name + (host.ssh.empty()
                        ? " has no ssh target and is not the conductor's host"
                        : " is not the conductor's host, so its provider must be ssh");
            return false;
        }
        if (host.provider == "ssh")
        {
            if (host.ssh.empty())
            {
                error = where(path) + ": host " + host.name + " has no ssh target";
                return false;
            }
            for (const auto& required : {std::make_pair("layoutRoot", &host.layoutRoot),
                                         std::make_pair("runRoot", &host.runRoot),
                                         std::make_pair("envScript", &host.envScript)})
            {
                if (required.second->empty())
                {
                    error = where(path) + ": host " + host.name + " (ssh) has no " +
                            required.first;
                    return false;
                }
            }
            if (host.launcher.empty())
            {
                host.launcher =
                    (std::filesystem::path(host.layoutRoot) / "build" / "pf_Launch").string();
            }
        }
    }

    // THE PLACEMENTS.
    if (const pf_JsonValue* placements = document.find("placements"))
    {
        if (!placements->isObject())
        {
            error = where(path) + ": placements is not an object";
            return false;
        }
        for (const auto& entry : placements->asObject())
        {
            std::string target;
            std::map<std::string, std::string> env;
            bool spawn = false;
            bool hasSpawn = false;
            if (entry.second.isObject())
            {
                // THE OBJECT FORM --
                // {"host": "<h>", "env": {"NAME": "VALUE", ...}, "spawn": true};
                // the string form stays the canonical short one. Refused by
                // name: a key other than host, env and spawn, no host, an env
                // that is not an object of string values, a NAME that is not
                // [A-Za-z_][A-Za-z0-9_]*, a VALUE carrying a newline or a NUL,
                // a spawn that is not a boolean.
                for (const auto& field : entry.second.asObject())
                {
                    if (field.first != "host" && field.first != "env" && field.first != "spawn")
                    {
                        error = where(path) + ": placement '" + entry.first + "' carries an unknown key '" +
                                field.first + "'";
                        return false;
                    }
                }
                const pf_JsonValue* hostValue = entry.second.find("host");
                if (hostValue == nullptr || !hostValue->tryGetString(target) || target.empty())
                {
                    error = where(path) + ": placement '" + entry.first + "' names no host";
                    return false;
                }
                if (const pf_JsonValue* envValue = entry.second.find("env"))
                {
                    if (!envValue->isObject())
                    {
                        error = where(path) + ": placement '" + entry.first + "' has an env that is not an object";
                        return false;
                    }
                    for (const auto& pair : envValue->asObject())
                    {
                        std::string value;
                        if (!pair.second.tryGetString(value))
                        {
                            error = where(path) + ": placement '" + entry.first + "' env '" + pair.first +
                                    "' is not a string";
                            return false;
                        }
                        if (!validEnvName(pair.first))
                        {
                            error = where(path) + ": placement '" + entry.first + "' env name '" + pair.first +
                                    "' is not [A-Za-z_][A-Za-z0-9_]*";
                            return false;
                        }
                        if (value.find('\n') != std::string::npos || value.find('\0') != std::string::npos)
                        {
                            error = where(path) + ": placement '" + entry.first + "' env '" + pair.first +
                                    "' carries a newline or a NUL";
                            return false;
                        }
                        env.emplace(pair.first, value);
                    }
                }
                if (const pf_JsonValue* spawnValue = entry.second.find("spawn"))
                {
                    if (!spawnValue->tryGetBoolean(spawn))
                    {
                        error = where(path) + ": placement '" + entry.first + "' has a spawn that is not a boolean";
                        return false;
                    }
                    hasSpawn = true;
                }
            }
            else if (!entry.second.tryGetString(target) || target.empty())
            {
                error = where(path) + ": placement '" + entry.first + "' names no host";
                return false;
            }
            if (out.hosts.find(target) == out.hosts.end())
            {
                error = where(path) + ": placement '" + entry.first + "' names host '" + target +
                        "', which the profile does not define";
                return false;
            }
            out.placements.emplace(entry.first, target);
            if (!env.empty()) out.placementEnv.emplace(entry.first, env);
            if (hasSpawn) out.placementSpawn.emplace(entry.first, spawn);
        }
    }

    readString(document, "defaultHost", out.defaultHost);
    if (out.defaultHost.empty()) out.defaultHost = out.conductorHost;
    if (out.hosts.find(out.defaultHost) == out.hosts.end())
    {
        error = where(path) + ": defaultHost '" + out.defaultHost + "' is not in hosts";
        return false;
    }

    if (const pf_JsonValue* infoRepo = document.find("infoRepo"))
    {
        if (!infoRepo->isObject())
        {
            error = where(path) + ": infoRepo is not an object";
            return false;
        }
        for (const auto& field : infoRepo->asObject())
        {
            if (field.first != "host")
            {
                error = where(path) + ": infoRepo carries an unknown key '" + field.first + "'";
                return false;
            }
            if (!field.second.isString())
            {
                error = where(path) + ": infoRepo key 'host' is not a string";
                return false;
            }
        }
        readString(*infoRepo, "host", out.infoRepoHost);
    }
    if (out.infoRepoHost.empty()) out.infoRepoHost = out.conductorHost;
    if (out.infoRepoHost != out.conductorHost)
    {
        error = where(path) + ": infoRepo.host '" + out.infoRepoHost +
                "' is not the conductor's host '" + out.conductorHost +
                "'; the InfoRepo runs on the conductor's host in this build";
        return false;
    }

    if (document.find("onChannelLoss") != nullptr)
    {
        readString(document, "onChannelLoss", out.onChannelLoss);
    }
    if (out.onChannelLoss != "keep" && out.onChannelLoss != "drain")
    {
        error = where(path) + ": onChannelLoss must be keep or drain, not '" + out.onChannelLoss +
                "'";
        return false;
    }

    profile = out;
    return true;
}

std::map<std::string, std::string> envFor(
    const pf_DeployProfile& profile,
    const std::string& instance,
    const std::string& binding,
    const std::string& serviceRole)
{
    // THE MOST SPECIFIC KEY WINS, exactly as hostFor() chooses the host; the
    // env of that key, else nothing (a key with a host and no env gives none).
    for (const std::string* key : {&instance, &binding, &serviceRole})
    {
        if (key->empty()) continue;
        if (profile.placements.find(*key) == profile.placements.end()) continue;
        const auto found = profile.placementEnv.find(*key);
        return found == profile.placementEnv.end() ? std::map<std::string, std::string>() : found->second;
    }
    return std::map<std::string, std::string>();
}

const pf_DeployProfileHost* hostFor(
    const pf_DeployProfile& profile,
    const std::string& instance,
    const std::string& binding,
    const std::string& serviceRole,
    std::string& hostName)
{
    hostName = profile.defaultHost;
    // THE MOST SPECIFIC KEY WINS: the instance, then the binding, then the role.
    for (const std::string* key : {&instance, &binding, &serviceRole})
    {
        if (key->empty()) continue;
        const auto found = profile.placements.find(*key);
        if (found != profile.placements.end())
        {
            hostName = found->second;
            break;
        }
    }
    const auto host = profile.hosts.find(hostName);
    return host == profile.hosts.end() ? nullptr : &host->second;
}

bool spawnFor(
    const pf_DeployProfile& profile,
    const std::string& instance,
    const std::string& binding,
    const std::string& serviceRole)
{
    // THE MOST SPECIFIC KEY WINS, exactly as hostFor() chooses the host; the
    // spawn of that key, else none (a key with a host and no spawn attaches).
    for (const std::string* key : {&instance, &binding, &serviceRole})
    {
        if (key->empty()) continue;
        if (profile.placements.find(*key) == profile.placements.end()) continue;
        const auto found = profile.placementSpawn.find(*key);
        return found != profile.placementSpawn.end() && found->second;
    }
    return false;
}

pf_JsonValue hostsJson(const pf_DeployProfile& profile)
{
    pf_JsonValue::Object hosts;
    for (const auto& entry : profile.hosts)
    {
        const pf_DeployProfileHost& host = entry.second;
        pf_JsonValue::Object object;
        object.emplace("address", pf_JsonValue(host.address));
        object.emplace("provider", pf_JsonValue(host.provider));
        if (!host.ssh.empty()) object.emplace("ssh", pf_JsonValue(host.ssh));
        if (!host.layoutRoot.empty()) object.emplace("layoutRoot", pf_JsonValue(host.layoutRoot));
        if (!host.runRoot.empty()) object.emplace("runRoot", pf_JsonValue(host.runRoot));
        if (!host.envScript.empty()) object.emplace("envScript", pf_JsonValue(host.envScript));
        if (!host.launcher.empty()) object.emplace("launcher", pf_JsonValue(host.launcher));
        hosts.emplace(entry.first, pf_JsonValue(std::move(object)));
    }
    return pf_JsonValue(std::move(hosts));
}

} // namespace pf_DeployProfiles
