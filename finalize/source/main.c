#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <3ds.h>

#include "basetik_bin.h"

#define CIFINISH_PATH "/cifinish.bin"

// 0x10
struct finish_db_header {
	u8 magic[8];
	u32 version;
	u32 title_count;
};

// 0x30
struct finish_db_entry_v1 {
	u64 title_id;
	u8 common_key_index; // unused by this program
	bool has_seed;
	u8 magic[6]; // "TITLE" and a null byte
	u8 title_key[0x10]; // unused by this program
	u8 seed[0x10];
};

// 0x20
// this one was accidential since I mixed up the order of the members in the script
//   and the finalize program, but a lot of users probably used the bad one so I need
//   to support this anyway.
struct finish_db_entry_v2 {
	u8 magic[6]; // "TITLE" and a null byte
	u64 title_id;
	bool has_seed;
	u8 padding;
	u8 seed[0x10];
} __attribute__((packed));

// 0x20
struct finish_db_entry_v3 {
	u8 magic[6]; // "TITLE" and a null byte
	bool has_seed;
	u64 title_id;
	u8 seed[0x10];
};

_Static_assert(sizeof(struct finish_db_header) == 0x10, "unexpected cifinish header size");
_Static_assert(sizeof(struct finish_db_entry_v3) == 0x20, "unexpected cifinish v3 entry size");

// 0x350
struct ticket_dumb {
	u8 unused1[0x1DC];
	u64 title_id_be;
	u8 unused2[0x16C];
} __attribute__((packed));

// the 3 versions are put into this struct
struct finish_db_entry_final {
	bool has_seed;
	u64 title_id;
	u8 seed[0x10];
	bool failed; // set while finalizing, not stored in the file
};

// from FBI:
// https://github.com/Steveice10/FBI/blob/6e3a28e4b674e0d7a6f234b0419c530b358957db/source/core/http.c#L440-L453
static Result FSUSER_AddSeed(u64 titleId, const void* seed) {
	u32 *cmdbuf = getThreadCommandBuffer();

	cmdbuf[0] = 0x087A0180;
	cmdbuf[1] = (u32) (titleId & 0xFFFFFFFF);
	cmdbuf[2] = (u32) (titleId >> 32);
	memcpy(&cmdbuf[3], seed, 16);

	Result ret = 0;
	if(R_FAILED(ret = svcSendSyncRequest(*fsGetSessionHandle()))) return ret;

	ret = cmdbuf[1];
	return ret;
}

int load_cifinish(char* path, struct finish_db_entry_final **entries)
{
	FILE *fp;
	struct finish_db_header header;

	struct finish_db_entry_v1 v1;
	struct finish_db_entry_v2 v2;
	struct finish_db_entry_v3 v3;

	struct finish_db_entry_final *tmp;

	int i;
	size_t read;
	long file_size;
	size_t entry_size;

	printf("Reading %s...\n", path);
	fp = fopen(path, "rb");
	if (!fp)
	{
		printf("Failed to open file. Does it exist?\n");
		return -1;
	}

	// the size is used to check the title count before allocating
	if (fseek(fp, 0, SEEK_END) != 0 || (file_size = ftell(fp)) < 0 || fseek(fp, 0, SEEK_SET) != 0)
	{
		printf("Couldn't get the file size.\n");
		goto fail;
	}

	read = fread(&header, sizeof(header), 1, fp);
	if (read != 1)
	{
		printf("Couldn't read the header.\n");
		printf("  Is the file corrupt?\n");
		goto fail;
	}

	if (memcmp(header.magic, "CIFINISH", 8))
	{
		printf("CIFINISH magic not found.\n");
		goto fail;
	}

	printf("CIFINISH version: %lu\n", header.version);

	if (header.version > 3)
	{
		printf("This version of custom-install-finalize is\n");
		printf("  too old. Please update to a new release.\n");
		goto fail;
	}

	if (header.version == 0)
	{
		printf("Unknown CIFINISH version.\n");
		goto fail;
	}

	if (header.version == 1)
		entry_size = sizeof(struct finish_db_entry_v1);
	else if (header.version == 2)
		entry_size = sizeof(struct finish_db_entry_v2);
	else
		entry_size = sizeof(struct finish_db_entry_v3);

	if (header.title_count > (file_size - sizeof(header)) / entry_size)
	{
		printf("The title count doesn't fit in the file.\n");
		printf("  Is the file corrupt?\n");
		goto fail;
	}

	*entries = calloc(header.title_count, sizeof(struct finish_db_entry_final));
	if (!*entries) {
		printf("Couldn't allocate memory.\n");
		printf("This should never happen.\n");
		goto fail;
	}
	tmp = *entries;

	if (header.version == 1)
	{
		for (i = 0; i < header.title_count; i++)
		{
			read = fread(&v1, sizeof(v1), 1, fp);
			if (read != 1)
			{
				printf("Couldn't read a full entry.\n");
				printf("  Is the file corrupt?\n");
				goto fail;
			}

			if (memcmp(v1.magic, "TITLE", 6))
			{
				printf("Couldn't find TITLE magic for entry.\n");
				printf("  Is the file corrupt?\n");
				goto fail;
			}
			tmp[i].has_seed = v1.has_seed;
			tmp[i].title_id = v1.title_id;
			memcpy(tmp[i].seed, v1.seed, 16);
		}
	} else if (header.version == 2) {
		for (i = 0; i < header.title_count; i++)
		{
			read = fread(&v2, sizeof(v2), 1, fp);
			if (read != 1)
			{
				printf("Couldn't read a full entry.\n");
				printf("  Is the file corrupt?\n");
				goto fail;
			}

			if (memcmp(v2.magic, "TITLE", 6))
			{
				printf("Couldn't find TITLE magic for entry.\n");
				printf("  Is the file corrupt?\n");
				goto fail;
			}
			tmp[i].has_seed = v2.has_seed;
			tmp[i].title_id = v2.title_id;
			memcpy(tmp[i].seed, v2.seed, 16);
		}
	} else if (header.version == 3) {
		for (i = 0; i < header.title_count; i++)
		{
			read = fread(&v3, sizeof(v3), 1, fp);
			if (read != 1)
			{
				printf("Couldn't read a full entry.\n");
				printf("  Is the file corrupt?\n");
				goto fail;
			}

			if (memcmp(v3.magic, "TITLE", 6))
			{
				printf("Couldn't find TITLE magic for entry.\n");
				printf("  Is the file corrupt?\n");
				goto fail;
			}
			tmp[i].has_seed = v3.has_seed;
			tmp[i].title_id = v3.title_id;
			memcpy(tmp[i].seed, v3.seed, 16);
		}
	}

	fclose(fp);
	return header.title_count;

fail:
	fclose(fp);
	return -1;
}

Result check_title_exist(u64 title_id, u64 *ticket_ids, u32 ticket_ids_length,  u64 *title_ids, u32 title_ids_length)
{
	Result ret = -2;

	for (u32 i = 0; i < ticket_ids_length; i++)
	{
		if (ticket_ids[i] == title_id)
		{
			ret++;
			break;
		}
	}

	for (u32 i = 0; i < title_ids_length; i++)
	{
		if (title_ids[i] == title_id)
		{
			ret++;
			break;
		}
	}

	return ret;
}

// how many content infos are read at a time
#define CONTENT_INFO_COUNT 64
// content indexes are 16-bit
#define MAX_CONTENT_COUNT 0x10000

// gets the infos of the contents that are installed for a title, starting at offset
// total is set to how many there are for the title, read to how many were put in infos
Result list_installed_contents(u64 title_id, u32 offset, AM_ContentInfo *infos, u32 *total, u32 *read)
{
	Result res;
	Handle *am_handle = amGetSessionHandle();
	Handle am_net_handle = *am_handle;
	Handle am_app_handle = 0;
	bool is_dlc = (u32)(title_id >> 32) == 0x0004008C;
	u32 count;

	*total = 0;
	*read = 0;

	// the commands for DLC titles need another service than the one amInit uses
	if (is_dlc)
	{
		res = srvGetServiceHandle(&am_app_handle, "am:app");
		if (R_FAILED(res))
			return res;
		*am_handle = am_app_handle;
		res = AMAPP_GetNumExistingDLCContentInfos(total, title_id, MEDIATYPE_SD);
	}
	else
	{
		res = AM_GetNumExistingContentInfos(total, title_id, MEDIATYPE_SD);
	}

	if (R_SUCCEEDED(res) && offset < *total)
	{
		count = *total - offset;
		if (count > CONTENT_INFO_COUNT)
			count = CONTENT_INFO_COUNT;

		if (is_dlc)
			res = AMAPP_ListExistingDLCContentInfos(read, infos, offset, count, title_id, MEDIATYPE_SD);
		else
			res = AM_ListExistingContentInfos(read, infos, offset, count, title_id, MEDIATYPE_SD);
	}

	if (is_dlc)
	{
		*am_handle = am_net_handle;
		svcCloseHandle(am_app_handle);
	}

	return res;
}

// checks if the installed tickets give the right to use every content that is installed for a title
// returns 1 if they do, 0 if at least one content isn't covered, or -1 if this couldn't be checked
int check_title_rights(u64 title_id)
{
	static AM_ContentInfo infos[CONTENT_INFO_COUNT];
	u32 total = 0;
	u32 offset = 0;
	u32 read = 0;
	u8 has_rights = 0;

	do
	{
		memset(infos, 0, sizeof(infos));
		if (R_FAILED(list_installed_contents(title_id, offset, infos, &total, &read)))
			return -1;
		// a title can't have more contents than this, so anything above it isn't a real answer
		if (total > MAX_CONTENT_COUNT || read == 0 || read > CONTENT_INFO_COUNT)
			return -1;

		for (u32 i = 0; i < read; i++)
		{
			if (R_FAILED(AM_CheckContentRights(&has_rights, title_id, infos[i].index)))
				return -1;
			if (!has_rights)
				return 0;
		}
		offset += read;
	} while (offset < total);

	return 1;
}

// rewrites the file (version 3) with only the entries that failed
int save_failed_cifinish(char* path, struct finish_db_entry_final *entries, int title_count, u32 failed_count)
{
	FILE *fp;
	struct finish_db_header header;
	struct finish_db_entry_v3 v3;

	fp = fopen(path, "wb");
	if (!fp)
	{
		printf("Failed to open %s for writing.\n", path);
		return -1;
	}

	memset(&header, 0, sizeof(header));
	memcpy(header.magic, "CIFINISH", 8);
	header.version = 3;
	header.title_count = failed_count;
	if (fwrite(&header, sizeof(header), 1, fp) != 1)
		goto fail;

	for (int i = 0; i < title_count; i++)
	{
		if (!entries[i].failed)
			continue;

		memset(&v3, 0, sizeof(v3));
		memcpy(v3.magic, "TITLE", 6);
		v3.has_seed = entries[i].has_seed;
		v3.title_id = entries[i].title_id;
		memcpy(v3.seed, entries[i].seed, 16);
		if (fwrite(&v3, sizeof(v3), 1, fp) != 1)
			goto fail;
	}

	if (fclose(fp) != 0)
	{
		printf("Failed to write %s.\n", path);
		return -1;
	}
	return 0;

fail:
	printf("Failed to write %s.\n", path);
	fclose(fp);
	return -1;
}

void finalize_install(void)
{
	Result res;
	Handle ticketHandle;
	struct ticket_dumb ticket_buf;
	struct finish_db_entry_final *entries = NULL;
	int title_count;	

	u32 titles_read;
	u32 tickets_read;

	res = AM_GetTitleCount(MEDIATYPE_SD, &titles_read);

	if (R_FAILED(res))
	{
		return;
	}

	res = AM_GetTicketCount(&tickets_read);

	if (R_FAILED(res))
	{
		return;
	}

	u64 *installed_ticket_ids = malloc(sizeof(u64) * tickets_read );
	u64 *installed_title_ids  = malloc(sizeof(u64) * titles_read  );

	res = AM_GetTitleList(&titles_read, MEDIATYPE_SD, titles_read, installed_title_ids);

	if (R_FAILED(res))
	{
		goto exit;
	}

	res = AM_GetTicketList(&tickets_read, tickets_read, 0, installed_ticket_ids);

	if (R_FAILED(res))
	{
		goto exit;
	}

	title_count = load_cifinish(CIFINISH_PATH, &entries);

	if (title_count == -1)
	{
		goto exit;
	}
	else if (title_count == 0)
	{
		printf("No titles to finalize.\n");
		goto exit;
	}

	memcpy(&ticket_buf, basetik_bin, basetik_bin_size);

	Result exist_res = 0;
	int rights_res = 0;
	bool old_ticket;

	for (int i = 0; i < title_count; ++i)
	{
		exist_res = check_title_exist(entries[i].title_id, installed_ticket_ids, tickets_read, installed_title_ids, titles_read);

		// a ticket from an older version of a title may not cover contents that were added later, like a manual
		// using such a content fails with "The SD card was removed", so those titles still get a new ticket
		// the old ticket is not removed, it may be one from the eShop
		old_ticket = false;
		if (R_SUCCEEDED(exist_res))
		{
			rights_res = check_title_rights(entries[i].title_id);
			old_ticket = rights_res == 0;
			if (rights_res < 0)
				printf("Couldn't check the ticket of %016llx.\n", entries[i].title_id);
		}

		if (R_SUCCEEDED(exist_res) && !old_ticket)
		{
			printf("No need to finalize %016llx, skipping...\n", entries[i].title_id);

			if (entries[i].has_seed)
			{
				// the seed may have failed on an earlier run, so it is tried again
				// this is not counted as a failure, since an error here may only mean the seed is already there
				res = FSUSER_AddSeed(entries[i].title_id, entries[i].seed);
				if (R_FAILED(res))
				{
					printf("Couldn't add seed (it may already exist): %08lx\n", res);
				}
			}
			continue;
		}

		printf("Finalizing %016llx...\n", entries[i].title_id);
		if (old_ticket)
			printf("The old ticket doesn't cover all contents,\nadding a new one.\n");

		ticket_buf.title_id_be = __builtin_bswap64(entries[i].title_id);

		res = AMNET_InstallTicketBegin(&ticketHandle);
		if (R_FAILED(res))
		{
			printf("Failed to begin ticket install: %08lx\n", res);
			// no abort here, there is no open ticket handle
			entries[i].failed = true;
			continue;
		}

		res = FSFILE_Write(ticketHandle, NULL, 0, &ticket_buf, sizeof(struct ticket_dumb), 0);
		if (R_FAILED(res))
		{
			printf("Failed to write ticket: %08lx\n", res);
			AMNET_InstallTicketAbort(ticketHandle);
			entries[i].failed = true;
			continue;
		}

		res = AMNET_InstallTicketFinish(ticketHandle);
		if (R_FAILED(res))
		{
			printf("Failed to finish ticket install: %08lx\n", res);
			AMNET_InstallTicketAbort(ticketHandle);
			entries[i].failed = true;
			continue;
		}

		// running this again wouldn't help, so the title is not kept in the file
		if (old_ticket && check_title_rights(entries[i].title_id) == 0)
			printf("The new ticket didn't help.\nReinstall this title with FBI.\n");

		if (entries[i].has_seed)
		{
			res = FSUSER_AddSeed(entries[i].title_id, entries[i].seed);
			if (R_FAILED(res) && old_ticket)
			{
				// this title was finalized before, so the seed is probably already there, same as above
				printf("Couldn't add seed (it may already exist): %08lx\n", res);
			}
			else if (R_FAILED(res))
			{
				printf("Failed to install seed: %08lx\n", res);
				entries[i].failed = true;
				continue;
			}
		}
	}

	u32 failed_count = 0;
	for (int i = 0; i < title_count; ++i)
	{
		if (entries[i].failed)
			failed_count++;
	}

	if (failed_count == 0)
	{
		printf("Deleting %s...\n", CIFINISH_PATH);
		unlink(CIFINISH_PATH);
	}
	else if (save_failed_cifinish(CIFINISH_PATH, entries, title_count, failed_count) == 0)
	{
		printf("\n%lu title(s) failed and are kept in %s.\n", failed_count, CIFINISH_PATH);
		printf("Run custom-install-finalize again to retry them.\n");
	}
	else
	{
		printf("\n%s may be damaged.\n", CIFINISH_PATH);
		printf("Delete it, then install these titles\nagain with custom-install:\n");
		for (int i = 0; i < title_count; ++i)
		{
			if (entries[i].failed)
				printf("  %016llx\n", entries[i].title_id);
		}
	}

	exit:

	free(entries);
	free(installed_ticket_ids);
	free(installed_title_ids);
	return;
}

int main(int argc, char* argv[])
{
	amInit();
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	printf("custom-install-finalize v1.8\n");

	finalize_install();
	// print this at the end in case it gets pushed off the screen
	printf("\nRepository:\n");
	printf("  https://github.com/ihaveamac/custom-install\n");
	printf("\nPress START or B to exit.\n");

	// Main loop
	while (aptMainLoop())
	{
		gspWaitForVBlank();
		gfxSwapBuffers();
		hidScanInput();

		// Your code goes here
		u32 kDown = hidKeysDown();
		if (kDown & KEY_START || kDown & KEY_B)
			break; // break in order to return to hbmenu
	}

	gfxExit();
	amExit();
	return 0;
}
