#pragma once

void webServerInit();

// Chiama ogni loop() — processa comandi in coda dai callback async
void webServerProcess();
