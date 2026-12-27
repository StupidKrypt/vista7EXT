/* pipename.h - the service's pipe: its name, and what a client asks of it. */
#ifndef VX_PIPENAME_H
#define VX_PIPENAME_H
/* Read and write, right by right. Not GENERIC_WRITE: for a pipe that includes the right to add an instance of it
 * (FILE_CREATE_PIPE_INSTANCE, the same bit as FILE_APPEND_DATA; Microsoft Learn, "Named Pipe Security and Access
 * Rights"), with which a user would answer other users' requests in the service's name. The service gives users these
 * rights and no more (vxauto/pipe.c), so a client that asked for GENERIC_WRITE would be refused. */
#define VX_PIPE_ASK 0x0012019B      /* FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES */
#define VX_PIPE_ASK_SDDL L"0x12019b"
#endif
