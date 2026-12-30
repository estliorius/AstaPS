package emu.grasscutter.task;

import emu.grasscutter.Grasscutter;
import java.util.*;
import org.quartz.*;
import org.quartz.impl.StdSchedulerFactory;
import org.reflections.Reflections;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

@SuppressWarnings({"UnusedReturnValue", "unused"})
public final class TaskMap {
    private static final Logger logger = LoggerFactory.getLogger(TaskMap.class);
    private final Map<String, TaskHandler> tasks = new LinkedHashMap<>();
    private final SchedulerFactory schedulerFactory;
    private Scheduler scheduler;
    private boolean closed;

    public TaskMap() {
        this(false);
    }

    public TaskMap(boolean scan) {
        this(new StdSchedulerFactory());
        if (scan) {
            try {
                this.scan();
            } catch (RuntimeException | Error failure) {
                try {
                    shutdown();
                } catch (RuntimeException | Error cleanup) {
                    if (cleanup != failure) failure.addSuppressed(cleanup);
                }
                throw failure;
            }
        }
    }

    TaskMap(SchedulerFactory schedulerFactory) {
        this.schedulerFactory = schedulerFactory;
    }

    public static TaskMap getInstance() {
        return Grasscutter.getGameServer().getTaskMap();
    }

    private synchronized Scheduler scheduler() throws SchedulerException {
        if (closed) throw new SchedulerException("Task map is shut down");
        if (scheduler == null) scheduler = schedulerFactory.getScheduler();
        return scheduler;
    }

    /** Release Quartz workers even if startup failed after scanning the handlers. */
    public void shutdown() {
        Scheduler owned;
        Map<String, TaskHandler> handlers;
        synchronized (this) {
            if (closed) return;
            closed = true;
            owned = scheduler;
            handlers = getHandlers();
            tasks.clear();
        }
        // Never wait for Quartz callbacks while holding the map lock.
        if (owned != null) {
            try {
                owned.shutdown(false);
            } catch (SchedulerException e) {
                logger.error("Failed to shut down task scheduler", e);
            }
        }
        handlers.forEach(TaskMap::disable);
    }

    public synchronized void resetNow() {
        // Preserve the actual registration keys and only restart jobs we successfully removed.
        var snapshot = getHandlers();
        snapshot.keySet().removeIf(name -> !cancelTask(name));

        snapshot.forEach((name, task) -> {
            if (!task.getClass().getAnnotation(Task.class).executeImmediatelyAfterReset()) return;
            try {
                task.restartExecute();
            } catch (Exception e) {
                logger.error("Failed to execute task {} during reset", name, e);
            }
        });

        snapshot.forEach(this::registerTask);
    }

    public synchronized TaskMap unregisterTask(TaskHandler task) {
        // A plugin may register a handler under a name different from its annotation.
        for (var entry : this.tasks.entrySet()) {
            if (entry.getValue() == task) {
                cancelTask(entry.getKey());
                break;
            }
        }
        return this;
    }

    public synchronized boolean pauseTask(String taskName) {
        try {
            Scheduler scheduler = scheduler();
            scheduler.pauseJob(new JobKey(taskName));
        } catch (SchedulerException e) {
            logger.error("Failed to pause task {}", taskName, e);
            return false;
        }
        return true;
    }

    public synchronized boolean resumeTask(String taskName) {
        try {
            Scheduler scheduler = scheduler();
            scheduler.resumeJob(new JobKey(taskName));
        } catch (SchedulerException e) {
            logger.error("Failed to resume task {}", taskName, e);
            return false;
        }
        return true;
    }

    public synchronized boolean cancelTask(String taskName) {
        TaskHandler task = this.tasks.get(taskName);
        if (task == null) return false;
        try {
            scheduler().deleteJob(new JobKey(taskName));
        } catch (SchedulerException e) {
            logger.error("Failed to delete task {}", taskName, e);
            return false;
        }

        this.tasks.remove(taskName);
        disable(taskName, task);
        return true;
    }

    private static void disable(String taskName, TaskHandler task) {
        try {
            task.onDisable();
        } catch (RuntimeException e) {
            logger.error("Failed to disable task {}", taskName, e);
        }
    }

    public synchronized TaskMap registerTask(String taskName, TaskHandler task) {
        if (closed || this.tasks.containsKey(taskName)) return this;
        Task annotation = task.getClass().getAnnotation(Task.class);

        // register task
        try {
            Scheduler scheduler = scheduler();
            JobDetail job = JobBuilder.newJob(task.getClass()).withIdentity(taskName).build();

            Trigger convTrigger =
                    TriggerBuilder.newTrigger()
                            .withIdentity(annotation.triggerName())
                            .withSchedule(
                                    CronScheduleBuilder.cronSchedule(
                                            annotation.taskCronExpression()))
                            .build();

            // RAMJobStore checks both keys up front in the bulk overload. The single-trigger
            // overload can leave an orphaned job behind when its trigger name already exists.
            scheduler.scheduleJob(job, Set.of(convTrigger), false);
        } catch (SchedulerException e) {
            logger.error("Failed to schedule task {}", taskName, e);
            return this;
        }

        this.tasks.put(taskName, task);
        try {
            if (annotation.executeImmediately()) {
                task.execute(null);
            }
            if (this.tasks.get(taskName) == task) task.onEnable();
        } catch (JobExecutionException | RuntimeException e) {
            logger.error("Failed to enable task {}", taskName, e);
            if (this.tasks.get(taskName) == task) cancelTask(taskName);
        }

        return this;
    }

    public synchronized List<TaskHandler> getHandlersAsList() {
        return new ArrayList<>(this.tasks.values());
    }

    public synchronized HashMap<String, TaskHandler> getHandlers() {
        return new LinkedHashMap<>(this.tasks);
    }

    public synchronized TaskHandler getHandler(String taskName) {
        return this.tasks.get(taskName);
    }

    private void scan() {
        Reflections reflector = Grasscutter.reflector;
        Set<Class<?>> classes = reflector.getTypesAnnotatedWith(Task.class);
        classes.forEach(annotated -> {
            try {
                Task taskData = annotated.getAnnotation(Task.class);
                Object object = annotated.getDeclaredConstructor().newInstance();
                if (object instanceof TaskHandler task) {
                    this.registerTask(taskData.taskName(), task);
                } else {
                    logger.error("Class {} is not a TaskHandler!", annotated.getName());
                }
            } catch (Exception exception) {
                logger.error(
                        "Failed to register task handler for {}",
                        annotated.getSimpleName(),
                        exception);
            }
        });
        try {
            Scheduler scheduler = scheduler();
            scheduler.start();
        } catch (SchedulerException e) {
            logger.error("Failed to start task scheduler", e);
        }
    }
}
