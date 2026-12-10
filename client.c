/*
 * Line-based client. Reads commands from stdin, sends each to the server,
 * prints the reply until END_MARKER.
 * 
 * ChatGPT was used to help in the debugging process of my code.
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
server_address.sin_port = htons(PORT); //Tells the server what port to start listening on (converts port number into network byte order)

inet_pton(AF_INET, DEFAULT_HOST, &server_address.sin_addr); //Converts the IPv4 into binary and saves it to the server address variable

if(connect(network_socket, (struct sockaddr*)&server_address, sizeof(server_address)) < 0){ //Attempt to connect with the server at the address and port specified
perror("Cannot connect to server");
        close(network_socket);
        exit(1);
} 
}

static int isFileAvailable(const char *request){
char response[MAX_LINE]; //A buffer to hold the response that the client gets from the server

if(send(network_socket, request, strlen(request), 0) < 0){ // Attempt to send request to server
    perror("Send failed");
    return -1;
} 

// Read the server's response
int response_bytes = recv(network_socket, response, sizeof(response) - 1, 0);

if(response_bytes > 0){
response[response_bytes] = '\0'; //add a null terminator at the end so the buffer knows when to stop

if(strncmp(response, "BUSY", 4) == 0){ //strncmp will result in 0 if the two strings are the same
    return 0; //File is in use
}
if(strncmp(response, "AVAILABLE", 9) == 0){
    return 1; //File is available for use
}
}else{
    perror("Receive failed");
    return -1;
}
return -1;
}


void availableFiles(){
    char request[] = "LIST";
    char file_list[MAX_LINE]; //Holds the file list
    send(network_socket, request, strlen(request), 0);

    // Receives the server's file list.
    int list_bytes = recv(network_socket, file_list, sizeof(file_list) - 1, 0);
    if(list_bytes > 0){
        file_list[list_bytes] = '\0'; //add a null terminator at the end so the buffer knows when to stop
    }

    // Prints the received list to the client's terminal given that files are separated by commas in the list
    printf("\nFiles on server:\n");

    char *file = strtok(file_list, ",");

    while (file != NULL) {

char *separator = strchr(file, ':');

    if (separator != NULL) {

        *separator = '\0';

        char *filename = file;
        char *status = separator + 1;

        printf("%s <%s>\n", filename, status);
    }

        file = strtok(NULL, ",");
    }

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

 // Initializes an existing section of memory to the size of the current file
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
    printf("Would you like to access a file (y/n): ");
    scanf("%9s", &user_response);
    if(strncmp(user_response, "yes", 3) == 0){
        char file_name[] = "";
availableFiles();
printf("Please enter the file you would like to access: ");
scanf("%1023s", &file_name);
nanoFile(file_name, network_socket);
nanoCloseSequence(file_name);
    }else{
        dprintf(network_socket, "Client quitting program");
        close(network_socket);
        return 0;
    }
}
}