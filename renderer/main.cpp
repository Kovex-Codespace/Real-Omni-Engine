#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>

int main() {
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR | SO_REUSEPORT, &opt, sizeof(opt));

    sockaddr_in address{AF_INET, htons(8080), INADDR_ANY};
    bind(server_fd, (struct sockaddr*)&address, sizeof(address));
    listen(server_fd, 10);
    std::cout << "\n========================================================" << std::endl;
    std::cout << "  [ROE Server] Online on port 8080                       " << std::endl;
    std::cout << "========================================================" << std::endl;

    while (true) {
        int client = accept(server_fd, NULL, NULL);
        if (client < 0) continue;

        std::ifstream file("renderer/editor.html");
        std::stringstream ss;
        ss << file.rdbuf();
        std::string body = ss.str();

        std::string res = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " 
                        + std::to_string(body.length()) + "\r\n\r\n" + body;
        send(client, res.c_str(), res.length(), 0);
        close(client);
    }
    return 0;
}
