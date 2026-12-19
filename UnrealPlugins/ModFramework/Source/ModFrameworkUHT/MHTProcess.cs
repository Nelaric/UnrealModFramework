// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using Microsoft.Extensions.Logging;

namespace Mod.UHT;

/// <summary>Owns a child process and forwards its diagnostics to UHT.</summary>
internal static class MHTProcess
{
	/// <summary>Child-process lines retained for failure messages.</summary>
	private const int DiagnosticTailLines = 12;
	/// <summary>Runs a native analysis command and waits for process exit and output.</summary>
	/// <param name="logger">UHT destination for tool diagnostics and timing.</param>
	/// <param name="executable">Native tool to start.</param>
	/// <param name="arguments">Unquoted arguments to encode for the process.</param>
	/// <param name="workingDirectory">Directory used by the child process.</param>
	/// <param name="timeoutSeconds">Deadline for exit and stream completion.</param>
	/// <param name="description">Stage identified in timing and failure messages.</param>
	/// <param name="allowedExitCode">Additional nonzero status accepted by the caller.</param>
	/// <param name="environment">Environment passed to the child process.</param>
	/// <param name="standardOutput">Optional borrowed stream for stdout. When absent, output joins diagnostics.</param>
	/// <returns>The accepted process exit status.</returns>
	/// <exception cref="UhtException">The deadline expires or the process returns another status.</exception>
	internal static int Run(
		ILogger logger,
		string executable,
		IReadOnlyList<string> arguments,
		string workingDirectory,
		int timeoutSeconds,
		string description = "ModFramework MHT",
		int allowedExitCode = 0,
		IReadOnlyDictionary<string, string>? environment = null,
		Stream? standardOutput = null
	)
	{
		var elapsed = Stopwatch.StartNew();
		using ManagedProcessGroup group = new();
		using ManagedProcess process = new(
			group,
			executable,
			CommandLineArguments.Join(arguments),
			workingDirectory,
			environment,
			Array.Empty<byte>(),
			ProcessPriorityClass.Normal,
			flags: standardOutput == null ? ManagedProcessFlags.MergeOutputPipes : ManagedProcessFlags.None
		);
		using CancellationTokenSource deadline = new(TimeSpan.FromSeconds(timeoutSeconds));
		Queue<string> diagnostics = new();
		try
		{
			Task.WhenAll(
					process.WaitForExitAsync(deadline.Token),
					ForwardOutput(process.StdErrText, logger, deadline.Token, diagnostics),
					standardOutput == null ? Task.CompletedTask : process.CopyToAsync(standardOutput, deadline.Token)
				)
				.WaitAsync(deadline.Token)
				.GetAwaiter()
				.GetResult();
		}
		catch (OperationCanceledException)
		{
			throw new UhtException($"{description}: process exceeded {timeoutSeconds} seconds.");
		}
		if (process.ExitCode != 0 && process.ExitCode != allowedExitCode)
		{
			throw new UhtException(
				$"{description} failed with exit code {process.ExitCode}." +
					(diagnostics.Count == 0 ? " See the process diagnostics above." : DescribeDiagnostics(diagnostics))
			);
		}
		logger.LogInformation("UMF timing {Stage} {Seconds:F3} s", description, elapsed.Elapsed.TotalSeconds);
		return process.ExitCode;
	}

	private static async Task ForwardOutput(StreamReader stream, ILogger logger, CancellationToken cancellation,
		Queue<string> diagnostics)
	{
		while (await stream.ReadLineAsync(cancellation) is string line)
		{
			logger.LogInformation("{MHTDiagnostic}", line);
			if (!string.IsNullOrWhiteSpace(line))
			{
				diagnostics.Enqueue(line.Trim());
				while (diagnostics.Count > DiagnosticTailLines)
				{
					diagnostics.Dequeue();
				}
			}
		}
	}

	/// <summary>Formats retained child-process diagnostics for a failure message.</summary>
	/// <param name="diagnostics">Recent non-empty diagnostic lines.</param>
	/// <returns>A newline-prefixed tail, or an empty string when nothing was retained.</returns>
	private static string DescribeDiagnostics(Queue<string> diagnostics)
	{
		return diagnostics.Count == 0 ? string.Empty : "\n" + string.Join("\n", diagnostics);
	}
}
