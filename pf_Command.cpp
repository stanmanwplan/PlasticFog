//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Command.h"

pf_Command::pf_Command()
{

}

pf_Command::~pf_Command()
{
	// The payload is this object's, exclusively: allocated in the member
	// initialiser, never installed from outside and never handed out (no member
	// function does either), and copied --
	// never aliased -- by the copy constructor and clone(). So there is
	// exactly one owner and this is it.
	delete m_Cmd_ptr;
	m_Cmd_ptr = nullptr;
}

pf_Command::pf_Command(const pf_Command& other)
{
	// m_Cmd_ptr is already a fresh allocation from the member initialiser;
	// this fills it in rather than adopting the source's pointer.
	copyFrom(other);
}

pf_Command& pf_Command::operator=(const pf_Command& other)
{
	if (this == &other) return *this;
	copyFrom(other);
	return *this;
}

void pf_Command::copyFrom(const pf_Command& other)
{
	// The live state is all in *m_Cmd_ptr: setCmd()/getCmd() and
	// addCmdOption()/getCmdOptions() read and write through that pointer.
	// m_Command and m_Options are written only by assignCommand() and are
	// copied too, so a copy is indistinguishable from its source.
	m_Command = other.m_Command;
	m_Options = other.m_Options;

	// Reuse this object's own allocation. Assigning through the pointers
	// keeps the invariant that m_Cmd_ptr is always the allocation this
	// pf_Command made for itself.
	if (m_Cmd_ptr == nullptr) m_Cmd_ptr = new pfCmd_ns::pfCmd;
	if (other.m_Cmd_ptr != nullptr)
	{
		m_Cmd_ptr->command = other.m_Cmd_ptr->command;
		m_Cmd_ptr->options = other.m_Cmd_ptr->options;
	}
}

void pf_Command::setCmd(pfCmd_ns::cmdId command)
{
	m_Cmd_ptr->command = command;
}

pfCmd_ns::cmdId pf_Command::getCmd()
{
	return m_Cmd_ptr->command;
}

void pf_Command::addCmdOption(string option, string value)
{
	m_Cmd_ptr->options.push_back(make_pair(option, value));
}

void pf_Command::clearCmdOptions()
{
	m_Cmd_ptr->options.clear();
}

pfCmd_ns::opts pf_Command::getCmdOptions()
{
	return m_Cmd_ptr->options;
}

void pf_Command::assignCommand(pf_Command pf_Command)
{
	m_Command = pf_Command.m_Command;
	for (unsigned int i = 0; i < pf_Command.m_Options.options.size(); i++)
			m_Options.options.push_back(pf_Command.m_Options.options[i]);
};

pf_Command* pf_Command::clone() const
{
	// One deep-copy implementation, not two: the copy constructor gives the
	// new object its OWN pfCmd payload, so a clone never shares m_Cmd_ptr
	// with its source. That is what lets two pf_Commands containers own
	// independent copies of the same logical command, which in turn is what
	// makes their unique_ptr elements safe rather than a double free.
	//
	// OWNERSHIP: the caller owns the returned pf_Command.
	return new pf_Command(*this);
}
