package emu.grasscutter.task;

import static org.junit.jupiter.api.Assertions.*;

import java.util.Properties;
import java.util.UUID;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.quartz.*;
import org.quartz.impl.StdSchedulerFactory;

class TaskMapTest {
    private Scheduler scheduler;
    private TaskMap tasks;

    @BeforeEach
    void setUp() throws SchedulerException {
        // Keep Quartz in standby. Only explicit reset callbacks can run in this test.
        var properties = new Properties();
        properties.setProperty(
                "org.quartz.scheduler.instanceName", "TaskMapTest-" + UUID.randomUUID());
        properties.setProperty("org.quartz.threadPool.threadCount", "1");
        properties.setProperty("org.quartz.jobStore.class", "org.quartz.simpl.RAMJobStore");
        var factory = new StdSchedulerFactory(properties);
        scheduler = factory.getScheduler();
        tasks = new TaskMap(factory);
    }

    @AfterEach
    void tearDown() throws SchedulerException {
        if (scheduler != null) scheduler.shutdown(true);
    }

    @Test
    void shutdownStopsQuartzAndDisablesEachTaskOnlyOnce() throws SchedulerException {
        var task = new RegularTask();
        tasks.registerTask("regular", task);
        tasks.shutdown();
        tasks.shutdown();
        tasks.registerTask("late", task);
        assertTrue(scheduler.isShutdown());
        assertTrue(tasks.getHandlers().isEmpty());
        assertEquals(1, task.enabled);
        assertEquals(1, task.disabled);
    }

    @Test
    void repeatedResetRetainsRegisteredNamesAndOnlyRunsOptedInHandlers() throws SchedulerException {
        var regular = new RegularTask();
        var reset = new ResetTask();
        tasks.registerTask("regular", regular).registerTask("alias", reset);

        for (int count = 1; count <= 2; ++count) {
            tasks.resetNow();

            assertSame(regular, tasks.getHandler("regular"));
            assertSame(reset, tasks.getHandler("alias"));
            assertTrue(scheduler.checkExists(new JobKey("regular")));
            assertTrue(scheduler.checkExists(new JobKey("alias")));
            assertEquals(count + 1, regular.enabled);
            assertEquals(count, regular.disabled);
            assertEquals(0, regular.executions);
            assertEquals(count + 1, reset.enabled);
            assertEquals(count, reset.disabled);
            assertEquals(count, reset.executions);
        }

        assertTrue(tasks.cancelTask("alias"));
        assertFalse(tasks.cancelTask("alias"));
        tasks.resetNow();
        assertEquals(2, reset.executions);
        assertFalse(scheduler.checkExists(new JobKey("alias")));
        assertTrue(scheduler.checkExists(new JobKey("regular")));
    }

    @Test
    void duplicateRegistrationCannotReplaceOrDisableTheActiveHandler() throws SchedulerException {
        var original = new ResetTask();
        var duplicate = new ResetTask();
        tasks.registerTask("alias", original).registerTask("alias", duplicate);
        tasks.unregisterTask(duplicate);

        assertSame(original, tasks.getHandler("alias"));
        assertTrue(scheduler.checkExists(new JobKey("alias")));
        assertEquals(0, duplicate.enabled);
        assertEquals(0, duplicate.disabled);

        tasks.unregisterTask(original);
        assertFalse(scheduler.checkExists(new JobKey("alias")));
        assertEquals(1, original.disabled);
        assertTrue(tasks.getHandlers().isEmpty());
    }

    @Test
    void rejectedTriggerDoesNotPublishAnUnscheduledHandler() throws SchedulerException {
        var original = new RegularTask();
        var duplicate = new RegularTask();
        tasks.registerTask("first", original).registerTask("second", duplicate);

        assertSame(original, tasks.getHandler("first"));
        assertNull(tasks.getHandler("second"));
        assertEquals(0, duplicate.enabled);
        assertTrue(scheduler.checkExists(new JobKey("first")));
        assertFalse(scheduler.checkExists(new JobKey("second")));
    }

    @Test
    void failedEnableReleasesTheRegistrationAndTriggerForRetry() throws SchedulerException {
        var failed = new RegularTask();
        failed.failOnEnable = true;
        tasks.registerTask("regular", failed);

        assertNull(tasks.getHandler("regular"));
        assertFalse(scheduler.checkExists(new JobKey("regular")));
        assertEquals(1, failed.disabled);

        var replacement = new RegularTask();
        tasks.registerTask("regular", replacement);
        assertSame(replacement, tasks.getHandler("regular"));
        assertTrue(scheduler.checkExists(new JobKey("regular")));
    }

    @Task(taskName = "regular", taskCronExpression = "0 0 0 * * ?", triggerName = "regularTrigger")
    public static class RegularTask extends TaskHandler {
        int enabled;
        int disabled;
        int executions;
        boolean failOnEnable;

        @Override
        public void onEnable() {
            if (failOnEnable) throw new IllegalStateException("enable failed");
            enabled++;
        }

        @Override
        public void onDisable() {
            disabled++;
        }

        @Override
        public void execute(JobExecutionContext context) {
            executions++;
        }
    }

    @Task(
            taskName = "reset",
            taskCronExpression = "0 0 0 * * ?",
            triggerName = "resetTrigger",
            executeImmediatelyAfterReset = true)
    public static class ResetTask extends RegularTask {}
}
