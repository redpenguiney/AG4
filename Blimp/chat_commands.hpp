#pragma once
#include "chat.hpp"
#include <string>
#include <vector>

class GameplaySession;
class PlayerInfo;

class IChatCommand {
public:
	~IChatCommand() = default;

	// returns true if message invoked the command (even if incorrectly) and the command itself is valid in this context.
	// If invoked successfully, nothing will go in the chat unless the command itself logs something/sends something.
	virtual bool TryExecute(GameplaySession* session, std::string message, PlayerInfo* sender) = 0;

protected:
	static std::vector<std::string> SplitArguments(std::string command);
};

std::vector<std::unique_ptr<IChatCommand>> LoadChatCommands();