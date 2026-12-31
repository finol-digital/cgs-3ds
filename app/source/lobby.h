// SPDX-License-Identifier: MIT
//
// The Multiplayer menu: hosts the selected game, or joins one that is found on the network or whose address is
// entered. It is shown over the main menu.

#pragma once

#include "input.h"

// LOBBY_HOST is for the selected game of the main menu. With LOBBY_JOIN, the host has told which game it is.
typedef enum { LOBBY_OPEN, LOBBY_CLOSED, LOBBY_HOST, LOBBY_JOIN } LobbyResult;

void lobbyOpen(const char *message); // connects to the network if it is not. The message may be ""
void lobbyClose(void);               // stops looking for games, but leaves the network on

LobbyResult lobbyUpdate(const Input *input);
void lobbyDrawTop(void);
void lobbyDrawBottom(void);
