/*
 * Headless smoke test in plain C99: create a device, copy bytes from one half of a GPU heap to the
 * other on the GPU, wait for the submission, and check the result from the CPU.
 *
 * Exit codes: 0 success, 1 failure, 77 no usable GPU device (treated as "skipped" by ctest).
 */
#include <nogfx/nogfx.h>

#include <stdio.h>
#include <string.h>

#define HALF_SIZE 4096u

static void on_error(const char* message, bool fatal)
{
    fprintf(stderr, "nogfx %s: %s\n", fatal ? "fatal" : "error", message);
}

int main(void)
{
    nogfx_set_error_callback(on_error);

    nogfx_device_desc device_desc = nogfx_default_device_desc();
    device_desc.timestamp_query_count = 0;

    nogfx_device_init init = nogfx_create_device(&device_desc);
    if (init.error != NOGFX_ERROR_NONE || init.device == NULL)
    {
        fprintf(stderr, "no usable device (error %u); skipping\n", (unsigned)init.error);
        return 77;
    }
    nogfx_device* device = init.device;

    const nogfx_device_caps* caps = nogfx_get_device_caps(device);
    printf("backend: %s\n", nogfx_get_backend() == NOGFX_BACKEND_METAL ? "Metal" : "Vulkan");
    printf("device:  %s\n", caps->device_name);
    printf("queues:  %u (general %u, compute %u, copy %u)\n", caps->queue_count, caps->general_queue_count, caps->compute_queue_count,
           caps->copy_queue_count);

    nogfx_texture_format_info info = nogfx_get_texture_format_info(NOGFX_FORMAT_BC7_UNORM);
    if (info.block_extent.x != 4 || info.bytes_per_block != 16)
    {
        fprintf(stderr, "unexpected format info\n");
        return 1;
    }

    int result = 1;
    nogfx_gpu_heap heap = nogfx_create_gpu_heap(device, 2 * HALF_SIZE, NOGFX_MEMORY_TYPE_CPU_VISIBLE);
    nogfx_timeline_semaphore* timeline = nogfx_create_timeline_semaphore(device, 0);
    nogfx_command_pool* pool = nogfx_create_command_pool(device, 0);
    if (heap.range.cpu == NULL || timeline == NULL || pool == NULL)
    {
        fprintf(stderr, "resource creation failed\n");
        goto cleanup;
    }

    for (unsigned i = 0; i < HALF_SIZE; ++i)
    {
        heap.range.cpu[i] = (uint8_t)(i * 31u + 7u);
    }
    memset(heap.range.cpu + HALF_SIZE, 0, HALF_SIZE);

    nogfx_gpu_range source = {heap.range.gpu, HALF_SIZE};
    nogfx_gpu_range destination = {heap.range.gpu + HALF_SIZE, HALF_SIZE};

    nogfx_command_buffer* commands = nogfx_begin_commands(pool);
    nogfx_copy_memory(commands, source, destination);
    /* Make the GPU write visible to the CPU read below. */
    nogfx_barrier(commands, NOGFX_STAGE_TRANSFER, NOGFX_ACCESS_TRANSFER_WRITE, NOGFX_STAGE_HOST, NOGFX_ACCESS_HOST_READ);
    nogfx_end_commands(commands);

    nogfx_submit_desc submit = nogfx_default_submit_desc();
    submit.commands = &commands;
    submit.command_count = 1;
    submit.completion.semaphore = timeline;
    submit.completion.value = 1;
    nogfx_submit(device, &submit, 0);
    nogfx_wait_timeline(submit.completion);

    if (nogfx_timeline_completed_value(timeline) < 1)
    {
        fprintf(stderr, "timeline did not advance\n");
    }
    else if (memcmp(heap.range.cpu, heap.range.cpu + HALF_SIZE, HALF_SIZE) != 0)
    {
        fprintf(stderr, "GPU copy produced the wrong bytes\n");
    }
    else
    {
        printf("GPU copy of %u bytes verified\n", HALF_SIZE);
        result = 0;
    }

cleanup:
    nogfx_wait_idle(device);
    if (pool != NULL)
    {
        nogfx_destroy_command_pool(pool);
    }
    if (timeline != NULL)
    {
        nogfx_destroy_timeline_semaphore(timeline);
    }
    if (heap.owner != NULL)
    {
        nogfx_destroy_gpu_heap(&heap);
    }
    nogfx_destroy_device(device);
    return result;
}
