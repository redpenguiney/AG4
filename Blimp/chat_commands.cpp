#include "chat_commands.hpp"
#include "chat.hpp"
#include "networking_engine.hpp"
#include <memory>
#include "gameplay_session.hpp"
#include <sstream>

class TeleportCommand : public IChatCommand {
	bool TryExecute(GameplaySession* session, std::string message, PlayerInfo* sender) override {
		if (!NetworkingEngine::Get().IsHost() || !sender->CanExecuteCommands()) return false;
		auto args = SplitArguments(message);
		if (args.size() == 0) return false;
		if (args[0] == "/teleport") {
			if (args.size() == 4) {
				glm::dvec3 pos = sender->GetBody()->GetPos();
				pos.x = std::stod(args[1]);
				pos.y = std::stod(args[2]);
				pos.z = std::stod(args[3]);
				sender->GetBody()->SetPos(pos);
			}
			return true;
		}
		return false;
	}
};

std::vector<std::unique_ptr<IChatCommand>> LoadChatCommands() {
	std::vector<std::unique_ptr<IChatCommand>> commands;

	commands.emplace_back(new TeleportCommand());

	return commands;
}

std::vector<std::string> IChatCommand::SplitArguments(std::string command) {
	std::string buf;                 // Have a buffer string
	std::stringstream ss(command);       // Insert the string into a stream

	std::vector<std::string> tokens; // Create vector to hold our words

	while (ss >> buf)
		tokens.push_back(buf);

	return tokens;
}
