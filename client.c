/*
 * Line-based client. Reads commands from stdin, sends each to the server,
 * prints the reply until END_MARKER.
 *
 *   ./client                     localhost:5001
 *   ./client 10.0.0.5 5001       custom host/port
 *   ./client < commands.txt      scripted (no prompt when stdin isn't a tty)
 */
#define _POSIX_C_SOURCE 200809L
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <dirent.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define FILE_DIRECTORY "../TextFileFolder/"

#define DEFAULT_HOST "127.0.0.1" //localhost
#define PORT         5001
#define MAX_LINE     1024 //maximum length of a line that can be read from stdin or sent to the server
#define END_MARKER   ".END."     //this is the marker that indicates the end of a server response

int network_socket;
static void connectToServer(void){
struct sockaddr_in server_address;
network_socket = socket(AF_INET, SOCK_STREAM, 0); //Ask the OS to create a new TCP socket

if(network_socket < 0){
    perror("cannot connect to server");
    exit(1);
}

memset(&server_address, 0, sizeof(server_address)); //allocate RAM to the connection according to its size

server_address.sin_family = AF_INET; //Tells the server that we are using a standard IPv4 address
server_address.sin_port = htrons(PORT); //Tells the server what port to start listening on

inet_pton(AF_INET, DEFAULT_HOST, &server_address.sin_addr); //Converts the IPv4 into binary and saves it to the server address variable

if(connect(network_socket, (struct socketaddr*)&server_address, sizeof(server_address)) < 0){ //Attempt to connect with the server at the address and port specified
perror("Cannot connect to server");
        close(network_socket);
        exit(1);
} 
}

static int isFileAvailable(const char *request){
char response[MAX_LINE]; //A buffer to hold the response that the client gets from the server

send(network_socket, request, strlen(request), 0); //Send request to server

// Read the server's response
int response_bytes = recv(network_socket, response, sizeof(response) - 1, 0);

if(response_bytes > 0){
response[response_bytes] = "\0"; //add a null terminator at the end so the buffer knows when to stop

if(strncmp(response, "BUSY", 4) == 0){ //strncmp will result in 0 if the two strings are the same
    return 0; //File is in use
}else{
    return 1; //File is available for use
}
}

}


void availableFiles(){
    DIR *currDirectory = opendir(FILE_DIRECTORY);

// Always check if the directory opened successfully
    if (currDirectory == NULL) {
        printf(network_socket, "Error: Could not open the directory.\n");
        return; // Exit the program with an error code
    }

    struct dirent *entry; //Directory entry

    printf(network_socket, "Files in directory:\n");
    while((entry =readdir(currDirectory)) != NULL){
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) { //d_name = actual name of the file, entry->d_name allows access to that name starting from the pointer
            int isAvailable = isFileAvailable(entry->d_name);
            if(isAvailable == 1){
               printf(network_socket, "%s <Available>, ", entry->d_name); 
            }else{
                printf(network_socket, "%s <Unavailable>, ", entry->d_name);
            }
        }
    }
    closedir(currDirectory);
}

void nanoFile(char fileName[], int client_fd){ //User opens file once selected and can edit

if(isFileAvailable(fileName) == 0){
     dprintf(client_fd, "Error: Could not open the file.\n");
     return;
}

 DIR *currDirectory = opendir(FILE_DIRECTORY);
 struct dirent *entry;
 struct dirent *currFile;
 while((entry =readdir(currDirectory)) != NULL){
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) { //d_name = actual name of the file, entry->d_name allows access to that name starting from the pointer
            if(strncmp(entry->d_name, fileName, sizeof(fileName)) == 0){
               currFile = entry;
            }
        }
    }
    closedir(currDirectory);

 // Allocates RAM for the file 
    int *ptr = (int *)malloc(sizeof(currFile));

    if (ptr == NULL) {
        return 1; // Allocation failed
    }

    char full_nano[256];
    snprintf(full_nano, sizeof(full_nano), "nano %s", FILE_DIRECTORY, fileName);
    system(full_nano);
}

void nanoCloseSequence(char *save_request[]){ // The sequence of events that occur when the user closes a file
send(network_socket,save_request, strlen(save_request), 0); //Sends the file name of the file the client wants saved
DIR *currDirectory = opendir(FILE_DIRECTORY);
 struct dirent *entry;
 struct dirent *currFile;
 while((entry =readdir(currDirectory)) != NULL){
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) { //d_name = actual name of the file, entry->d_name allows access to that name starting from the pointer
            if(strncmp(entry->d_name, save_request, sizeof(save_request)) == 0){
               currFile = entry;
            }
        }
    }
    closedir(currDirectory);
free(currFile); //Free the RAM allocated to the file
closef(save_request);
send(network_socket, currFile, strlen(currFile), 0);

}

int main(int argc, char *argv[]) {
    connectToServer();
while(1){
    char user_response[10];
    dprintf(network_socket, "Would you like to access a file (y/n): ");
    scanf("%s", &user_response);
    if(strncmp(user_response, "yes", 3) == 0){
        char file_name[] = "";
availableFiles();
dprintf(network_socket, "Please enter the file you would like to access: ");
scanf("%s", &file_name);
nanoFile(file_name, network_socket);
nanoCloseSequence(file_name);
    }else{
        dprintf(network_socket, "Client quitting program");
        close(network_socket);
        return 0;
    }
}
}