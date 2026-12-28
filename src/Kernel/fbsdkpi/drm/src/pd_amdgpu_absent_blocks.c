// SPDX-License-Identifier: MIT
// entry points of the display block left out of the build, hdcp, its calls report a failure status

void pd_amdgpu_absent_called(const char *name);
int printf(const char *fmt, ...);

void
pd_amdgpu_absent_called(const char *name)
{
	printf("amdgpu: %s is not built\n", name);
}

long
mod_hdcp_add_display(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}

long
mod_hdcp_process_event(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}

long
mod_hdcp_query_display(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}

long
mod_hdcp_remove_display(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}

long
mod_hdcp_reset_connection(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}

long
mod_hdcp_signal_type_to_operation_mode(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}

long
mod_hdcp_update_display(void)
{
	pd_amdgpu_absent_called(__func__);
	return 1;
}
